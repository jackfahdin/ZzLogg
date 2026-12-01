// SPDX-License-Identifier: GPL-3.0-or-later
#include "codesyntax.h"
#include "storagecontext.h"

#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>
#include <ksyntaxhighlighting_version.h>
#include <QVersionNumber>
#include <QCache>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QXmlStreamReader>
#include <QHash>
#include <QTimer>
#include <algorithm>
#include <iterator>
#include <limits>
#include <map>
#include <set>

namespace {
constexpr auto NoPlainTextBoundary = std::numeric_limits<quint64>::max();
constexpr size_t MaxCheckpoints = 128;
// Bound one synchronous lexer call; ordinary 20 KB log/source lines still
// preserve multiline state. The source callback applies the same 64 KiB cap.
constexpr int MaxLineLength = 64 * 1024;
constexpr quint64 CheckpointInterval = 1024;
// key is the stable session/menu token; definition is the KSyntaxHighlighting
// repository name. Menu order follows this table.
struct LanguageSpec {
    const char* key;
    const char* definition;
};
constexpr LanguageSpec kLanguages[] = {
    { "bash", "Bash" },         { "cpp", "C++" },      { "csharp", "C#" },
    { "cmake", "CMake" },       { "css", "CSS" },      { "diff", "Diff" },
    { "go", "Go" },             { "html", "HTML" },    { "ini", "INI Files" },
    { "java", "Java" },         { "js", "JavaScript" }, { "json", "JSON" },
    { "log", "Log File (advanced)" }, { "lua", "Lua" }, { "make", "Makefile" },
    { "markdown", "Markdown" }, { "powershell", "PowerShell" }, { "python", "Python" },
    { "rust", "Rust" },         { "sql", "SQL" },      { "toml", "TOML" },
    { "ts", "TypeScript" },     { "xml", "XML" },      { "yaml", "YAML" },
};
const char* definitionForKey( const QString& key )
{
    for ( const auto& spec : kLanguages ) {
        if ( key == QLatin1String( spec.key ) )
            return spec.definition;
    }
    return nullptr;
}
QString keyForDefinition( const QString& name )
{
    for ( const auto& spec : kLanguages ) {
        if ( name == QLatin1String( spec.definition ) )
            return QString::fromLatin1( spec.key );
    }
    // Exact repository names are stable and unique; the prefix prevents a new
    // definition from colliding with a historic session token.
    return QStringLiteral( "syntax:" ) + name;
}
KSyntaxHighlighting::Repository& repository()
{
    // Used exclusively on the GUI thread. A shared repository also ensures
    // definitions and their states belong to the same generation after reload.
    static KSyntaxHighlighting::Repository instance;
    const auto path = CodeSyntax::resourceDirectory();
    if ( !instance.customSearchPaths().contains( path ) )
        instance.addCustomSearchPath( path );
    return instance;
}
KSyntaxHighlighting::Definition definitionForLanguage( const QString& key )
{
    QString name;
    if ( const auto* oldName = definitionForKey( key ) )
        name = QString::fromLatin1( oldName );
    else if ( key.startsWith( QLatin1String( "syntax:" ) ) )
        name = key.mid( 7 );
    return repository().definitionForName( name );
}
bool isGenericLog( const QString& fileName )
{
    const auto name = QFileInfo( fileName ).fileName().toLower();
    return name.endsWith( QLatin1String( ".log" ) ) || name.contains( QLatin1String( ".log." ) )
           || name == QLatin1String( "syslog" ) || name.startsWith( QLatin1String( "syslog." ) );
}
bool looksLikeLogcat( const QString& text )
{
    // Require Logcat's timestamp + PID/TID + one-letter level + tag, or
    // its brief level/tag(pid) form. Generic timestamped application logs do
    // not satisfy this signature.
    static const QRegularExpression pattern( QStringLiteral(
        R"(^(?:(?:\d{4}-)?\d{2}-\d{2}\s+\d{2}:\d{2}:\d{2}\.\d{3,6}(?:\s+[+-]\d{4})?\s+\d+\s+\d+\s+[VDIWEFAS]\s+[^:]+:|[VDIWEFAS]/[^(:]+\(\s*\d+\s*\):))" ) );
    return pattern.match( text ).hasMatch();
}
bool validThemeColor(const QJsonValue& value)
{
    const auto color = value.toString();
    // Match ThemeData::readColor: QColor names alone are not accepted by the engine.
    return color.startsWith(QLatin1Char('#')) && QColor(color).isValid();
}
bool validTheme( const QByteArray& bytes )
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson( bytes, &error );
    if ( error.error != QJsonParseError::NoError || !document.isObject() )
        return false;
    const auto root = document.object();
    const auto metadata = root.value( QStringLiteral( "metadata" ) ).toObject();
    const auto styles = root.value( QStringLiteral( "text-styles" ) ).toObject();
    const auto editor = root.value( QStringLiteral( "editor-colors" ) ).toObject();
    if ( metadata.value( QStringLiteral( "name" ) ).toString().trimmed().isEmpty()
         || styles.isEmpty() || editor.isEmpty() )
        return false;
    const auto normal = styles.value( QStringLiteral( "Normal" ) ).toObject();
    if ( !validThemeColor(normal.value(QStringLiteral("text-color")))
         || !validThemeColor(editor.value(QStringLiteral("BackgroundColor"))) )
        return false;
    for ( auto it = editor.begin(); it != editor.end(); ++it ) {
        if ( !validThemeColor(it.value()) )
            return false;
    }
    for ( auto it = styles.begin(); it != styles.end(); ++it ) {
        if ( !it.value().isObject() )
            return false;
        const auto style = it.value().toObject();
        for ( auto attr = style.begin(); attr != style.end(); ++attr ) {
            if ( attr.key().endsWith( QLatin1String( "-color" ) )
                 && !validThemeColor(attr.value()) )
                return false;
        }
    }
    return true;
}
bool validDefinition( const QByteArray& bytes )
{
    QXmlStreamReader xml( bytes );
    QStringList stack;
    QSet<QString> contexts, styles, usedStyles, keywordLists, usedKeywordLists;
    QStringList contextReferences;
    QString definitionName;
    static const QSet<QString> rules = {
        QStringLiteral( "AnyChar" ), QStringLiteral( "DetectChar" ), QStringLiteral( "Detect2Chars" ),
        QStringLiteral( "IncludeRules" ), QStringLiteral( "Int" ), QStringLiteral( "keyword" ),
        QStringLiteral( "LineContinue" ), QStringLiteral( "RangeDetect" ), QStringLiteral( "RegExpr" ),
        QStringLiteral( "StringDetect" ), QStringLiteral( "WordDetect" ), QStringLiteral( "Float" ),
        QStringLiteral( "HlCOct" ), QStringLiteral( "HlCStringChar" ), QStringLiteral( "DetectIdentifier" ),
        QStringLiteral( "DetectSpaces" ), QStringLiteral( "HlCChar" ), QStringLiteral( "HlCHex" ),
    };
    bool rootSeen = false;
    while ( !xml.atEnd() ) {
        xml.readNext();
        if ( xml.isEndElement() ) {
            if ( !stack.isEmpty() )
                stack.removeLast();
            continue;
        }
        if ( !xml.isStartElement() )
            continue;
        const auto tag = xml.name().toString();
        const auto attributes = xml.attributes();
        const auto parent = stack.isEmpty() ? QString{} : stack.back();
        if ( stack.isEmpty() ) {
            if ( rootSeen || tag != QLatin1String( "language" )
                 || attributes.value( QLatin1String( "name" ) ).toString().trimmed().isEmpty()
                 || attributes.value( QLatin1String( "section" ) ).isEmpty()
                 || attributes.value( QLatin1String( "version" ) ).toInt() < 1 )
                return false;
            const auto kateVersion = attributes.value(QLatin1String("kateversion")).toString();
            static const QRegularExpression versionPattern(QStringLiteral(R"(^[0-9]+\.[0-9]+$)"));
            if (!versionPattern.match(kateVersion).hasMatch()
                || QVersionNumber::fromString(kateVersion) > QVersionNumber(
                    KSYNTAXHIGHLIGHTING_VERSION_MAJOR, KSYNTAXHIGHLIGHTING_VERSION_MINOR))
                return false;
            rootSeen = true;
            definitionName = attributes.value( QLatin1String( "name" ) ).toString();
        }
        if ( ( parent == QLatin1String( "context" ) || rules.contains( parent ) ) && !rules.contains( tag ) )
            return false;
        if ( ( tag == QLatin1String( "highlighting" ) && parent != QLatin1String( "language" ) )
             || ( ( tag == QLatin1String( "contexts" ) || tag == QLatin1String( "itemDatas" ) )
                  && parent != QLatin1String( "highlighting" ) ) )
            return false;
        if (tag == QLatin1String("list")) {
            const auto name = attributes.value(QLatin1String("name")).toString();
            if (parent != QLatin1String("highlighting") || name.isEmpty() || keywordLists.contains(name))
                return false;
            keywordLists.insert(name);
        }
        if (rules.contains(tag)) {
            static const QSet<QString> stringRules{"AnyChar", "StringDetect", "WordDetect", "RegExpr", "keyword"};
            if (stringRules.contains(tag) && attributes.value(QLatin1String("String")).isEmpty())
                return false;
            if ((tag == QLatin1String("DetectChar") || tag == QLatin1String("Detect2Chars")
                 || tag == QLatin1String("RangeDetect"))
                && attributes.value(QLatin1String("char")).size() != 1)
                return false;
            if ((tag == QLatin1String("Detect2Chars") || tag == QLatin1String("RangeDetect"))
                && attributes.value(QLatin1String("char1")).size() != 1)
                return false;
            if (tag == QLatin1String("IncludeRules") && attributes.value(QLatin1String("context")).isEmpty())
                return false;
            if (tag == QLatin1String("keyword"))
                usedKeywordLists.insert(attributes.value(QLatin1String("String")).toString());
        }
        if ( tag == QLatin1String( "context" ) ) {
            const auto name = attributes.value( QLatin1String( "name" ) ).toString();
            if ( parent != QLatin1String( "contexts" ) || name.isEmpty() || contexts.contains( name )
                 || attributes.value( QLatin1String( "attribute" ) ).isEmpty() )
                return false;
            contexts.insert( name );
        }
        if ( tag == QLatin1String( "itemData" ) ) {
            const auto name = attributes.value( QLatin1String( "name" ) ).toString();
            if ( parent != QLatin1String( "itemDatas" ) || name.isEmpty() || styles.contains( name )
                 || !attributes.value( QLatin1String( "defStyleNum" ) ).startsWith( QLatin1String( "ds" ) ) )
                return false;
            styles.insert( name );
        }
        const auto style = attributes.value( QLatin1String( "attribute" ) ).toString();
        if ( !style.isEmpty() )
            usedStyles.insert( style );
        for ( const auto& attribute : attributes ) {
            const auto name = attribute.name();
            if ( name == QLatin1String( "context" ) || name == QLatin1String( "lineEndContext" )
                 || name == QLatin1String( "lineEmptyContext" ) || name == QLatin1String( "fallthroughContext" ) )
                contextReferences.push_back( attribute.value().toString() );
        }
        if ( tag == QLatin1String( "RegExpr" )
             && attributes.value( QLatin1String( "dynamic" ) ) != QLatin1String( "true" )
             && attributes.value( QLatin1String( "dynamic" ) ) != QLatin1String( "1" )
             && !QRegularExpression( attributes.value( QLatin1String( "String" ) ).toString() ).isValid() )
            return false;
        stack.push_back( tag );
    }
    if ( xml.hasError() || !rootSeen || contexts.isEmpty() || styles.isEmpty() )
        return false;
    for (const auto& list : usedKeywordLists) {
        if (!keywordLists.contains(list)) return false;
    }
    for ( const auto& style : usedStyles ) {
        if ( !styles.contains( style ) )
            return false;
    }
    for ( auto context : contextReferences ) {
        // Accept includes from installed/bundled rules, but reject missing
        // dependencies before replacing the user's working resource.
        const auto separator = context.indexOf( QLatin1String( "##" ) );
        if ( separator >= 0 ) {
            const auto dependency = context.mid( separator + 2 );
            if ( dependency != definitionName
                 && !repository().definitionForName( dependency ).isValid() )
                return false;
            if ( dependency != definitionName )
                continue;
            context = context.left( separator );
        }
        while ( context.startsWith( QLatin1String( "#pop" ) ) )
            context.remove( 0, 4 );
        if ( context.startsWith( QLatin1Char( '!' ) ) )
            context.remove( 0, 1 );
        if ( !context.isEmpty() && context != QLatin1String( "#stay" ) && !contexts.contains( context ) )
            return false;
    }
    return true;
}
struct StoredSpan {
    int offset;
    int length;
    QColor light;
    QColor dark;
};
using StoredSpans = QVector<StoredSpan>;
class Lexer : public KSyntaxHighlighting::AbstractHighlighter {
public:
    StoredSpans spans;
    bool overflow = false;
    KSyntaxHighlighting::Theme light, dark;
    using AbstractHighlighter::highlightLine;

protected:
    void applyFormat( int offset, int length, const KSyntaxHighlighting::Format& format ) override
    {
        if ( overflow || length <= 0
             || ( !format.hasTextColor( light ) && !format.hasTextColor( dark ) ) )
            return;
        const auto lightColor = format.textColor( light );
        const auto darkColor = format.textColor( dark );
        if ( !spans.isEmpty() && spans.back().offset + spans.back().length == offset
             && spans.back().light == lightColor && spans.back().dark == darkColor ) {
            spans.back().length += length;
        }
        else if ( spans.size() < 128 ) {
            spans.push_back( { offset, length, lightColor, darkColor } );
        }
        else {
            // Dense minified text stays plain, but lexing continues so the next
            // line still receives the correct multiline state.
            spans.clear();
            overflow = true;
        }
    }
};
} // namespace

class CodeSyntax::Private {
public:
    ReadLine readLine;
    LineCount lineCount;
    Lexer lexer;
    QString fileName;
    QString language = QStringLiteral( "auto" );
    QString lightTheme, darkTheme;
    bool detectionPending = true;
    QTimer timer;
    // Cost includes a minimum per line, bounding both entries and format bytes.
    QCache<quint64, StoredSpans> cache{ 4 * 1024 * 1024 };
    std::map<quint64, KSyntaxHighlighting::State> checkpoints;
    std::set<quint64> pending;
    KSyntaxHighlighting::State state;
    quint64 nextLine = 0;
    quint64 plainFrom = NoPlainTextBoundary;
};

CodeSyntax::CodeSyntax( ReadLine readLine, LineCount lineCount, QObject* parent )
    : QObject( parent )
    , d( std::make_unique<Private>() )
{
    d->readLine = std::move( readLine );
    d->lineCount = std::move( lineCount );
    auto& repo = repository();
    updateThemes();
    connect( &repo, &KSyntaxHighlighting::Repository::aboutToReload, this, [ this ] {
        d->lexer.setDefinition( {} );
        invalidate();
    } );
    connect( &repo, &KSyntaxHighlighting::Repository::reloaded, this, [ this ] {
        updateThemes();
        chooseDefinition();
    } );
    d->timer.setSingleShot( true );
    connect( &d->timer, &QTimer::timeout, this, &CodeSyntax::processBatch );
    invalidate();
}
CodeSyntax::~CodeSyntax() = default;

QString CodeSyntax::language() const
{
    return d->language;
}
QString CodeSyntax::definitionName() const
{
    const auto definition = d->lexer.definition();
    return definition.isValid() ? definition.name() : QString{};
}
quint64 CodeSyntax::plainTextFrom() const
{
    return d->plainFrom;
}

void CodeSyntax::setFileName( const QString& fileName )
{
    if ( d->fileName == fileName )
        return;
    d->fileName = fileName;
    if ( d->language == QLatin1String( "auto" ) )
        chooseDefinition();
}
QVector<CodeSyntax::LanguageEntry> CodeSyntax::availableLanguages()
{
    QVector<LanguageEntry> entries;
    for ( const auto& definition : repository().definitions() ) {
        if ( !definition.isValid() || definition.isHidden() )
            continue;
        QString display = definition.translatedName();
        if ( definition.name() == QLatin1String( "INI Files" ) ) display = tr( "INI Files" );
        else if ( definition.name() == QLatin1String( "Log File (advanced)" ) ) display = tr( "Log File (advanced)" );
        else if ( definition.name() == QLatin1String( "Diff" ) ) display = tr( "Diff" );
        entries.push_back( { keyForDefinition( definition.name() ), display,
                             definition.translatedSection(), definition.extensions() } );
    }
    return entries;
}
QVector<CodeSyntax::ThemeEntry> CodeSyntax::availableThemes()
{
    QVector<ThemeEntry> result;
    for ( const auto& theme : repository().themes() ) {
        if ( theme.isValid() )
            result.push_back( { theme.name(),
                QColor( theme.editorColor( KSyntaxHighlighting::Theme::BackgroundColor ) ).lightness() < 128 } );
    }
    return result;
}
QString CodeSyntax::resourceDirectory()
{
    const auto root = StorageContext::isInstalled() ? StorageContext::current().dataRoot()
        : QStandardPaths::writableLocation( QStandardPaths::AppDataLocation );
    return QDir( root ).filePath( QStringLiteral( "syntax-highlighting" ) );
}
void CodeSyntax::reloadDefinitions()
{
    repository().reload();
}
bool CodeSyntax::importResource( const QString& filePath, bool theme, QString* error )
{
    if ( error )
        error->clear();
    const auto fail = [ error ]( const QString& message ) {
        if ( error )
            *error = message;
        return false;
    };
    const auto info = QFileInfo( filePath );
    if ( info.suffix().compare( theme ? QLatin1String( "theme" ) : QLatin1String( "xml" ), Qt::CaseInsensitive ) != 0 )
        return fail( tr( "Choose an XML syntax definition or a .theme file." ) );
    QFile source( filePath );
    if ( !source.open( QIODevice::ReadOnly ) )
        return fail( source.errorString() );
    // Resources are small configuration files, not arbitrary document input.
    constexpr qint64 MaxResourceSize = 4 * 1024 * 1024;
    const auto bytes = source.read( MaxResourceSize + 1 );
    if ( bytes.size() > MaxResourceSize )
        return fail( tr( "Syntax resources must be smaller than 4 MiB." ) );
    if ( source.error() != QFileDevice::NoError )
        return fail( source.errorString() );
    if ( theme ? !validTheme( bytes ) : !validDefinition( bytes ) )
        return fail( theme ? tr( "The theme file is invalid or incomplete." )
                           : tr( "The syntax definition is invalid or incomplete." ) );
    const auto directory = QDir( resourceDirectory() ).filePath(
        theme ? QStringLiteral( "themes" ) : QStringLiteral( "syntax" ) );
    if ( !QDir().mkpath( directory ) )
        return fail( tr( "Cannot create syntax resource directory: %1" ).arg( directory ) );
    // Normalize the suffix because the repository scans lowercase *.xml/*.theme.
    const auto name = info.completeBaseName() + ( theme ? QStringLiteral( ".theme" ) : QStringLiteral( ".xml" ) );
    QSaveFile destination( QDir( directory ).filePath( name ) );
    if ( !destination.open( QIODevice::WriteOnly ) )
        return fail( destination.errorString() );
    if ( destination.write( bytes ) != bytes.size() || !destination.commit() )
        return fail( destination.errorString() );
    reloadDefinitions();
    return true;
}
void CodeSyntax::setThemes( const QString& light, const QString& dark )
{
    if ( d->lightTheme == light && d->darkTheme == dark )
        return;
    d->lightTheme = light;
    d->darkTheme = dark;
    updateThemes();
    invalidate();
}
void CodeSyntax::updateThemes()
{
    auto& repo = repository();
    d->lexer.light = repo.theme( d->lightTheme );
    d->lexer.dark = repo.theme( d->darkTheme );
    if ( !d->lexer.light.isValid() )
        d->lexer.light = repo.defaultTheme( KSyntaxHighlighting::Repository::LightTheme );
    if ( !d->lexer.dark.isValid() )
        d->lexer.dark = repo.defaultTheme( KSyntaxHighlighting::Repository::DarkTheme );
    d->lexer.setTheme( d->lexer.light );
}
void CodeSyntax::setLanguage( const QString& language )
{
    const auto definition = definitionForLanguage( language );
    const bool known = language == QLatin1String( "auto" )
                       || language == QLatin1String( "plain" )
                       || ( definition.isValid() && !definition.isHidden() );
    const QString normalized = known ? language : QStringLiteral( "auto" );
    if ( d->language == normalized )
        return;
    d->language = normalized;
    chooseDefinition();
}
void CodeSyntax::chooseDefinition()
{
    auto& repo = repository();
    KSyntaxHighlighting::Definition definition;
    bool retryDetection = false;
    if ( d->language == QLatin1String( "auto" ) ) {
        const bool genericLog = isGenericLog( d->fileName );
        definition = genericLog ? repo.definitionForName( QStringLiteral( "Log File (advanced)" ) )
                                : repo.definitionForFileName( d->fileName );
        const auto originalSuffix = QFileInfo(d->fileName).suffix();
        const auto suffix = originalSuffix.toLower();
        // Preserve the previous case-insensitive extension support without
        // overriding exact distinctions such as .C (C++) versus .c (C).
        if (!definition.isValid() && originalSuffix != suffix) {
            auto normalized = d->fileName;
            normalized.chop(originalSuffix.size());
            normalized += suffix;
            definition = repo.definitionForFileName(normalized);
        }
        // The repository prefers permissive JSONC for *.json. Keep the existing
        // strict JSON behavior; *.jsonc still follows the repository's mapping.
        if ( suffix == QLatin1String( "json" ) )
            definition = repo.definitionForName( QStringLiteral( "JSON" ) );
        if ( genericLog || suffix == QLatin1String( "txt" ) || !definition.isValid() ) {
            const auto count = std::min<quint64>( d->lineCount(), 24 );
            retryDetection = count == 0;
            int sampled = 0;
            for ( quint64 i = 0; i < count && sampled < 16 * 1024; ++i ) {
                const auto line = d->readLine( i );
                if ( !line )
                    continue;
                const auto prefix = line->left( std::min( 1024, 16 * 1024 - sampled ) );
                sampled += static_cast<int>( prefix.size() );
                if ( looksLikeLogcat( prefix ) ) {
                    definition = repo.definitionForName( QStringLiteral( "Logcat" ) );
                    break;
                }
            }
        }
    }
    else if ( d->language != QLatin1String( "plain" ) ) {
        definition = definitionForLanguage( d->language );
    }
    d->lexer.setDefinition( definition );
    invalidate();
    d->detectionPending = retryDetection;
}
void CodeSyntax::invalidate()
{
    d->timer.stop();
    d->pending.clear();
    d->cache.clear();
    d->checkpoints.clear();
    d->state = {};
    d->checkpoints.emplace( 0, d->state );
    d->nextLine = 0;
    d->plainFrom = NoPlainTextBoundary;
    d->detectionPending = d->language == QLatin1String( "auto" );
    Q_EMIT changed();
}
void CodeSyntax::invalidateFrom(quint64 firstChangedLine)
{
    if (firstChangedLine == 0 || (d->language == QLatin1String("auto") && firstChangedLine < 24)) {
        invalidate();
        return;
    }
    for (const auto line : d->cache.keys())
        if (line >= firstChangedLine) d->cache.remove(line);
    d->checkpoints.erase(d->checkpoints.upper_bound(firstChangedLine), d->checkpoints.end());
    if (d->nextLine > firstChangedLine) {
        const auto checkpoint = std::prev(d->checkpoints.upper_bound(firstChangedLine));
        d->nextLine = checkpoint->first;
        d->state = checkpoint->second;
    }
    if (d->plainFrom >= firstChangedLine) d->plainFrom = NoPlainTextBoundary;
    if (!d->pending.empty() && !d->timer.isActive()) d->timer.start(1);
    Q_EMIT changed();
}
QVector<CodeSyntax::Span> CodeSyntax::formats( quint64 line, bool dark )
{
    QVector<Span> result;
    if ( d->detectionPending && d->lineCount() > 0 )
        chooseDefinition();
    if ( !d->lexer.definition().isValid() || line >= d->lineCount() || line >= d->plainFrom )
        return result;
    if ( const auto* cached = d->cache.object( line ) ) {
        result.reserve( cached->size() );
        for ( const auto& span : *cached ) {
            const auto color = dark ? span.dark : span.light;
            if ( color.isValid() )
                result.push_back( { span.offset, span.length, color } );
        }
    }
    else if ( d->pending.size() < 4096 ) {
        d->pending.insert( line );
        if ( !d->timer.isActive() )
            d->timer.start( 1 );
    }
    return result;
}
void CodeSyntax::processBatch()
{
    QElapsedTimer budget;
    budget.start();
    bool visibleChanged = false;
    // Bound GUI work by elapsed time, not a tiny fixed line count. Distant
    // requests must replay preceding syntax states; yielding every 32 cheap
    // lines makes timer/event-loop latency dominate large-file highlighting.
    while ( budget.elapsed() < 3 && !d->pending.empty() ) {
        const quint64 target = *d->pending.begin();
        if ( target >= d->lineCount() || target >= d->plainFrom ) {
            d->pending.erase( d->pending.begin() );
            continue;
        }
        // Resume at the closest known state, never at a guessed empty state.
        auto checkpoint = std::prev( d->checkpoints.upper_bound( target ) );
        if ( d->nextLine > target || d->nextLine < checkpoint->first ) {
            d->nextLine = checkpoint->first;
            d->state = checkpoint->second;
        }
        const auto text = d->readLine( d->nextLine );
        if ( !text || text->size() > MaxLineLength ) {
            // Only built-in generic log definitions are independent records.
            // Source code and Logcat's long format can carry multiline state:
            // after an unreadable line, never invent their continuation state.
            const auto name = d->lexer.definition().name();
            const bool independentLog = d->lexer.definition().filePath().startsWith( QLatin1Char( ':' ) )
                && ( name == QLatin1String( "Log File (advanced)" )
                     || name == QLatin1String( "Log File (simplified)" ) );
            if ( !independentLog ) {
                d->plainFrom = d->nextLine;
                d->pending.clear();
                visibleChanged = true;
                break;
            }
            d->state = {};
            if ( d->pending.erase( d->nextLine ) != 0 ) {
                d->cache.insert( d->nextLine, new StoredSpans, 1024 );
                visibleChanged = true;
            }
            ++d->nextLine;
            continue;
        }
        d->lexer.spans.clear();
        d->lexer.overflow = false;
        d->state = d->lexer.highlightLine( *text, d->state );
        if ( d->pending.erase( d->nextLine ) != 0 ) {
            const int cost = std::max( 1024, static_cast<int>( d->lexer.spans.size() )
                                                 * static_cast<int>( sizeof( StoredSpan ) ) );
            d->cache.insert( d->nextLine, new StoredSpans( d->lexer.spans ), cost );
            visibleChanged = true;
        }
        ++d->nextLine;
        if ( d->nextLine % CheckpointInterval == 0 ) {
            d->checkpoints.insert_or_assign( d->nextLine, d->state );
            // Keep recent states and the initial state. Revisiting evicted
            // regions replays from a valid checkpoint instead of guessing.
            if ( d->checkpoints.size() > MaxCheckpoints )
                d->checkpoints.erase( std::next( d->checkpoints.begin() ) );
        }
    }
    if ( !d->pending.empty() )
        d->timer.start( 1 );
    if ( visibleChanged )
        Q_EMIT changed();
}
