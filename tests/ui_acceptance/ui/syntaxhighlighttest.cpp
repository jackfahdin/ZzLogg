#include "codesyntax.h"
#include "storagecontext.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <QSignalSpy>
#include <QTimer>
#include <QtTest>

class SyntaxHighlightTest : public QObject {
    Q_OBJECT
    QTemporaryDir dataDirectory;
    static bool writeFile( const QString& path, const QByteArray& data )
    {
        QFile file( path );
        return file.open( QIODevice::WriteOnly ) && file.write( data ) == data.size();
    }
private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY( dataDirectory.isValid() );
        QVERIFY( StorageContext::install( { StorageMode::CustomDirectory, dataDirectory.path(), {}, false } ) );
    }
    void customResourcesRefreshAndInvalidImportKeepsValidFile()
    {
        QTemporaryDir source;
        QVERIFY( source.isValid() );
        const auto path = source.filePath( "example.xml" );
        const QByteArray xml = R"(<?xml version="1.0"?><language name="Test Custom" section="Other" version="1" kateversion="5.0" extensions="*.zzcustom"><highlighting><contexts><context name="Normal" attribute="Normal" lineEndContext="#stay"><StringDetect String="MARKER" attribute="Special"/></context></contexts><itemDatas><itemData name="Normal" defStyleNum="dsNormal"/><itemData name="Special" defStyleNum="dsKeyword" color="#123456"/></itemDatas></highlighting></language>)";
        CodeSyntax first( []( quint64 ) { return QString( "MARKER" ); }, [] { return quint64{ 1 }; } );
        CodeSyntax second( []( quint64 ) { return QString( "MARKER" ); }, [] { return quint64{ 1 }; } );
        first.setFileName( "a.zzcustom" );
        second.setFileName( "b.zzcustom" );
        QVERIFY( first.definitionName().isEmpty() );
        QVERIFY( writeFile( path, xml ) );
        QString error;
        QVERIFY2( CodeSyntax::importResource( path, false, &error ), qPrintable( error ) );
        QCOMPARE( first.definitionName(), QString( "Test Custom" ) );
        QCOMPARE( second.definitionName(), QString( "Test Custom" ) );
        QTRY_VERIFY( !first.formats( 0, false ).isEmpty() );
        QTRY_VERIFY( !second.formats( 0, false ).isEmpty() );
        QCOMPARE( first.formats( 0, false ).front().color, QColor( "#123456" ) );
        QVERIFY( writeFile( path, QByteArray( "<language name=" ) ) );
        QVERIFY( !CodeSyntax::importResource( path, false, &error ) );
        QVERIFY( !error.isEmpty() );
        auto invalidRule = xml;
        invalidRule.replace( "StringDetect", "NotASyntaxRule" );
        QVERIFY( writeFile( path, invalidRule ) );
        QVERIFY( !CodeSyntax::importResource( path, false, &error ) );
        auto missingDependency = xml;
        missingDependency.replace( "StringDetect String=\"MARKER\"", "IncludeRules context=\"##Missing Test Dependency\"" );
        QVERIFY( writeFile( path, missingDependency ) );
        QVERIFY( !CodeSyntax::importResource( path, false, &error ) );
        QFile installed( CodeSyntax::resourceDirectory() + "/syntax/example.xml" );
        QVERIFY( installed.open( QIODevice::ReadOnly ) );
        QCOMPARE( installed.readAll(), xml );
        // QFile on Windows does not share deletion: close the verification
        // handle before QSaveFile atomically replaces this resource below.
        installed.close();
        QVERIFY( writeFile( path, "<language name='Test Custom'/>" ) );
        QVERIFY( !CodeSyntax::importResource( path, false, &error ) );
        auto updated = xml;
        updated.replace( "#123456", "#654321" );
        // lineEndContext is optional in KSyntaxHighlighting; its default is #stay.
        updated.replace( " lineEndContext=\"#stay\"", "" );
        QVERIFY( writeFile( path, updated ) );
        QVERIFY2( CodeSyntax::importResource( path, false, &error ), qPrintable( error ) );
        QTRY_VERIFY( !first.formats( 0, false ).isEmpty() );
        QTRY_VERIFY( !second.formats( 0, false ).isEmpty() );
        QCOMPARE( first.formats( 0, false ).front().color, QColor( "#654321" ) );
        QCOMPARE( second.formats( 0, false ).front().color, QColor( "#654321" ) );
        const auto languages = CodeSyntax::availableLanguages();
        const auto found = std::find_if( languages.begin(), languages.end(), []( const auto& entry ) { return entry.display == "Test Custom"; } );
        QVERIFY( found != languages.end() );
        QCOMPARE( found->section, QString( "Other" ) );
        QVERIFY( found->extensions.contains( "*.zzcustom" ) );
        first.setLanguage( found->key );
        QCOMPARE( first.definitionName(), QString( "Test Custom" ) );
    }
    void invalidDefinitionsKeepInstalledFile_data()
    {
        QTest::addColumn<QByteArray>("from");
        QTest::addColumn<QByteArray>("to");
        QTest::newRow("missing-engine-version") << QByteArray("kateversion=\"5.0\"") << QByteArray{};
        QTest::newRow("future-engine-version") << QByteArray("kateversion=\"5.0\"") << QByteArray("kateversion=\"999.0\"");
        QTest::newRow("missing-rule-pattern") << QByteArray(" String=\"MARKER\"") << QByteArray{};
        QTest::newRow("missing-keyword-list") << QByteArray("StringDetect") << QByteArray("keyword");
    }
    void invalidDefinitionsKeepInstalledFile()
    {
        QFETCH(QByteArray, from);
        QFETCH(QByteArray, to);
        QTemporaryDir source;
        const auto path = source.filePath("validation.xml");
        const QByteArray xml = R"(<?xml version="1.0"?><language name="Test Validation" section="Other" version="1" kateversion="5.0" extensions="*.zzvalidation"><highlighting><contexts><context name="Normal" attribute="Normal" lineEndContext="#stay"><StringDetect String="MARKER" attribute="Special"/></context></contexts><itemDatas><itemData name="Normal" defStyleNum="dsNormal"/><itemData name="Special" defStyleNum="dsKeyword" color="#123456"/></itemDatas></highlighting></language>)";
        QVERIFY(writeFile(path, xml));
        QString error;
        QVERIFY2(CodeSyntax::importResource(path, false, &error), qPrintable(error));
        auto broken = xml;
        broken.replace(from, to);
        QVERIFY(writeFile(path, broken));
        QVERIFY(!CodeSyntax::importResource(path, false, &error));
        QVERIFY(!error.isEmpty());
        QFile installed(CodeSyntax::resourceDirectory() + "/syntax/validation.xml");
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), xml);
        CodeSyntax syntax([](quint64) { return QString("MARKER"); }, [] { return quint64{1}; });
        syntax.setFileName("example.zzvalidation");
        QTRY_VERIFY(!syntax.formats(0, false).isEmpty());
        QCOMPARE(syntax.formats(0, false).front().color, QColor("#123456"));
    }
    void themeNamedColorsCannotOverwriteValidTheme()
    {
        QTemporaryDir source;
        const auto path = source.filePath("validation.theme");
        const QByteArray theme = R"({"metadata":{"name":"Validation Theme","revision":1},"text-styles":{"Normal":{"text-color":"#eeeeee"}},"editor-colors":{"BackgroundColor":"#202020"}})";
        QVERIFY(writeFile(path, theme));
        QString error;
        QVERIFY2(CodeSyntax::importResource(path, true, &error), qPrintable(error));
        auto broken = theme;
        broken.replace("#eeeeee", "white");
        QVERIFY(writeFile(path, broken));
        QVERIFY(!CodeSyntax::importResource(path, true, &error));
        QFile installed(CodeSyntax::resourceDirectory() + "/themes/validation.theme");
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), theme);
    }
    void customThemesApplyIndependentlyAndRejectInvalidData()
    {
        QTemporaryDir source;
        const auto path = source.filePath( "example.theme" );
        const QByteArray theme = R"({"metadata":{"name":"Test Night","revision":1},"text-styles":{"Normal":{"text-color":"#eeeeee"},"DataType":{"text-color":"#102030"}},"editor-colors":{"BackgroundColor":"#111111"}})";
        QVERIFY( writeFile( path, theme ) );
        QString error;
        QVERIFY2( CodeSyntax::importResource( path, true, &error ), qPrintable( error ) );
        const auto themes = CodeSyntax::availableThemes();
        const auto found = std::find_if( themes.begin(), themes.end(), []( const auto& entry ) { return entry.name == "Test Night"; } );
        QVERIFY( found != themes.end() );
        QVERIFY( found->dark );
        CodeSyntax syntax( []( quint64 ) { return QString( "int value = 42;" ); }, [] { return quint64{ 1 }; } );
        syntax.setLanguage( "cpp" );
        QTRY_VERIFY( !syntax.formats( 0, false ).isEmpty() );
        const auto originalLight = syntax.formats( 0, false ).front().color;
        syntax.setThemes( {}, "Test Night" );
        QTRY_VERIFY( !syntax.formats( 0, true ).isEmpty() );
        QCOMPARE( syntax.formats( 0, true ).front().color, QColor( "#102030" ) );
        QCOMPARE( syntax.formats( 0, false ).front().color, originalLight );
        syntax.setThemes( "Test Night", "missing theme" );
        QTRY_VERIFY( !syntax.formats( 0, false ).isEmpty() );
        QCOMPARE( syntax.formats( 0, false ).front().color, QColor( "#102030" ) );
        QVERIFY( syntax.formats( 0, true ).front().color != QColor( "#102030" ) );
        QVERIFY( writeFile( path, "{\"metadata\":{\"name\":\"Test Night\"}}" ) );
        QVERIFY( !CodeSyntax::importResource( path, true, &error ) );
        QVERIFY( !error.isEmpty() );
        QFile installed( CodeSyntax::resourceDirectory() + "/themes/example.theme" );
        QVERIFY( installed.open( QIODevice::ReadOnly ) );
        QCOMPARE( installed.readAll(), theme );
    }

    void detection()
    {
        CodeSyntax syntax( []( quint64 ) { return QString{}; }, [] { return quint64{ 0 }; } );
        syntax.setFileName( "example.cpp" );
        QCOMPARE( syntax.definitionName(), QString( "C++" ) );
        syntax.setFileName( "example.java" );
        QCOMPARE( syntax.definitionName(), QString( "Java" ) );
        syntax.setFileName( "example.json" );
        QCOMPARE( syntax.definitionName(), QString( "JSON" ) );
        syntax.setFileName( "example.log" );
        QCOMPARE( syntax.definitionName(), QString( "Log File (advanced)" ) );
        syntax.setFileName( "example.rs" );
        QCOMPARE( syntax.definitionName(), QString( "Rust" ) );
        syntax.setFileName( "example.md" );
        QCOMPARE( syntax.definitionName(), QString( "Markdown" ) );
        syntax.setFileName( "CMakeLists.txt" );
        QCOMPARE( syntax.definitionName(), QString( "CMake" ) );
        syntax.setFileName( "example.zzunknown" );
        QVERIFY( syntax.definitionName().isEmpty() );
        syntax.setLanguage( "cpp" );
        QCOMPARE( syntax.definitionName(), QString( "C++" ) );
        syntax.setLanguage( "plain" );
        QVERIFY( syntax.definitionName().isEmpty() );
    }
    void caseInsensitiveExtensionCompatibility_data()
    {
        QTest::addColumn<QString>("fileName");
        QTest::addColumn<QString>("definition");
        QTest::newRow("xml") << QString("FILE.XML") << QString("XML");
        QTest::newRow("python") << QString("FILE.PY") << QString("Python");
        QTest::newRow("cpp") << QString("FILE.CPP") << QString("C++");
        QTest::newRow("uppercase-c") << QString("file.C") << QString("C++");
    }
    void caseInsensitiveExtensionCompatibility()
    {
        QFETCH(QString, fileName);
        QFETCH(QString, definition);
        CodeSyntax syntax([](quint64) { return QString{}; }, [] { return quint64{0}; });
        syntax.setFileName(fileName);
        QCOMPARE(syntax.definitionName(), definition);
    }
    void fullRepositoryDetection()
    {
        CodeSyntax syntax( []( quint64 ) { return QString{}; }, [] { return quint64{ 0 }; } );
        syntax.setFileName( "widget.qml" );
        QCOMPARE( syntax.definitionName(), QString( "QML" ) );
        const auto languages = CodeSyntax::availableLanguages();
        const auto qml = std::find_if( languages.begin(), languages.end(), []( const auto& entry ) {
            return entry.display == QLatin1String( "QML" );
        } );
        QVERIFY( qml != languages.end() );
        syntax.setLanguage( qml->key );
        QCOMPARE( syntax.definitionName(), QString( "QML" ) );
        syntax.setLanguage( "cpp" );
        QCOMPARE( syntax.definitionName(), QString( "C++" ) );
    }
    void logcatDetectedAfterLoad()
    {
        QStringList lines;
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setFileName( "device.log" );
        QCOMPARE( syntax.definitionName(), QString( "Log File (advanced)" ) );
        lines = { "--------- beginning of main", "12-01 10:22:33.123  123  456 I ActivityManager: Started" };
        syntax.invalidate();
        QTRY_VERIFY( !syntax.formats( 1, false ).isEmpty() );
        QCOMPARE( syntax.definitionName(), QString( "Logcat" ) );
        syntax.setFileName( "device.txt" );
        QCOMPARE( syntax.definitionName(), QString( "Logcat" ) );
        syntax.setLanguage( "log" );
        QCOMPARE( syntax.definitionName(), QString( "Log File (advanced)" ) );
    }
    void moderateLongLinePreservesState()
    {
        QStringList lines{ QString( 20000, 'x' ) + "/*", "int comment;", "*/ int code;" };
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setLanguage( "cpp" );
        QTRY_VERIFY( !syntax.formats( 1, false ).isEmpty() );
        QCOMPARE( syntax.formats( 1, false ).size(), 1 );
        const auto comment = syntax.formats( 1, false ).front().color;
        QTRY_VERIFY( !syntax.formats( 2, false ).isEmpty() );
        QVERIFY( syntax.formats( 2, false ).back().color != comment );
    }
    void logRecoversAfterExtremeRecord()
    {
        QStringList lines{ QString( 300000, 'x' ), "2026-12-01 10:22:33 ERROR failed" };
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setLanguage( "log" );
        QTRY_VERIFY( !syntax.formats( 1, false ).isEmpty() );
        QVERIFY( syntax.formats( 0, false ).isEmpty() );
    }
    void appendingPreservesStableSyntaxCheckpoints()
    {
        quint64 count = 100001, reads = 0;
        CodeSyntax syntax([&](quint64) { ++reads; return QString("int value = 42;"); },
                          [&] { return count; });
        syntax.setLanguage("cpp");
        // Building the initial 100k-line index takes longer on Intel macOS runners.
        QTRY_VERIFY_WITH_TIMEOUT(!syntax.formats(count - 1, false).isEmpty(), 60000);
        reads = 0;
        ++count;
        syntax.invalidateFrom(count - 2);
        QTRY_VERIFY_WITH_TIMEOUT(!syntax.formats(count - 1, false).isEmpty(), 10000);
        QVERIFY2(reads < 1024, qPrintable(QString::number(reads)));
    }
    void appendingToPartialLineReplaysMultilineState()
    {
        QStringList lines{"/*", "comment", "*"};
        CodeSyntax syntax([&](quint64 i) { return lines.at(qsizetype(i)); },
                          [&] { return quint64(lines.size()); });
        syntax.setLanguage("cpp");
        QTRY_VERIFY(!syntax.formats(1, false).isEmpty());
        const auto comment = syntax.formats(1, false).front().color;
        QTRY_VERIFY(!syntax.formats(2, false).isEmpty());
        lines[2] = "*/";
        lines.append("int value = 42;");
        syntax.invalidateFrom(2);
        QTRY_VERIFY(!syntax.formats(3, false).isEmpty());
        QVERIFY(syntax.formats(3, false).front().color != comment);
        QTRY_VERIFY(!syntax.formats(1, false).isEmpty());
        QCOMPARE(syntax.formats(1, false).front().color, comment);
    }
    void multilineAndInvalidation()
    {
        QStringList lines{ "/* comment", "int inside = 1;", "*/ int outside = 2;" };
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setLanguage( "cpp" );
        // Request only a filtered result: the opening comment is not visible.
        QTRY_VERIFY( !syntax.formats( 1, false ).isEmpty() );
        const auto comment = syntax.formats( 1, false ).front().color;
        QTRY_VERIFY( !syntax.formats( 2, false ).isEmpty() );
        QVERIFY( syntax.formats( 2, false ).back().color != comment );
        lines[ 0 ] = "int normal = 0;";
        syntax.invalidate();
        QTRY_VERIFY( !syntax.formats( 1, false ).isEmpty() );
        QVERIFY( syntax.formats( 1, false ).front().color != comment );
        const auto light = syntax.formats( 1, false ).front().color;
        QVERIFY( syntax.formats( 1, true ).front().color != light );
    }
    void languagesAndRawStrings()
    {
        QStringList lines{ "auto s = R\"tag(first", "int stillString;", ")tag\"; int n = 4;" };
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setLanguage( "cpp" );
        QTRY_VERIFY( !syntax.formats( 1, false ).isEmpty() );
        QCOMPARE( syntax.formats( 1, false ).size(), 1 );
        syntax.setLanguage( "java" );
        lines = { "public class Test { String s = \"hi\"; // comment" };
        syntax.invalidate();
        QTRY_VERIFY( syntax.formats( 0, false ).size() >= 3 );
        syntax.setLanguage( "json" );
        lines = { "{\"key\": true, \"n\": 42, \"s\": \"text\"}" };
        syntax.invalidate();
        QTRY_VERIFY( syntax.formats( 0, false ).size() >= 4 );
    }
    void extremeLineFallback()
    {
        QStringList lines{ QString( 300000, 'x' ) + "/*", "int mustRemainPlain;" };
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setLanguage( "cpp" );
        QSignalSpy changed( &syntax, &CodeSyntax::changed );
        QVERIFY( syntax.formats( 1, false ).isEmpty() );
        QTRY_VERIFY( changed.count() > 0 );
        QVERIFY( syntax.formats( 1, false ).isEmpty() );
        QCOMPARE( syntax.plainTextFrom(), quint64( 0 ) );
    }
    void denseLinesStayBoundedAndPreserveState()
    {
        QString dense;
        for ( int i = 0; i < 1000; ++i )
            dense += "0, ";
        QStringList lines{ dense + "/*", "int comment;", "*/ int code;" };
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setLanguage( "cpp" );
        QSignalSpy changed( &syntax, &CodeSyntax::changed );
        QVERIFY( syntax.formats( 0, false ).isEmpty() );
        QTRY_VERIFY( changed.count() > 0 );
        QVERIFY( syntax.formats( 0, false ).isEmpty() );
        QTRY_VERIFY( !syntax.formats( 1, false ).isEmpty() );
        QCOMPARE( syntax.formats( 1, false ).size(), 1 );
        const auto comment = syntax.formats( 1, false ).front().color;
        QTRY_VERIFY( !syntax.formats( 2, false ).isEmpty() );
        QVERIFY( syntax.formats( 2, false ).back().color != comment );
        const auto count = changed.count();
        for ( int i = 0; i < 100; ++i )
            syntax.formats( 0, false );
        QTest::qWait( 30 );
        QCOMPARE( changed.count(), count );
    }
    void refusesOversizedInput()
    {
        int reads = 0;
        CodeSyntax syntax(
            [ & ]( quint64 ) -> std::optional<QString> {
                ++reads;
                return std::nullopt;
            },
            [] { return quint64( 200000 ); } );
        syntax.setLanguage( "java" );
        QSignalSpy changed( &syntax, &CodeSyntax::changed );
        syntax.formats( 5, false );
        QTRY_VERIFY( changed.count() > 0 );
        QCOMPARE( reads, 1 );
        QCOMPARE( syntax.plainTextFrom(), quint64( 0 ) );
    }
    void continuesBeyondFormerLineLimit()
    {
        quint64 reads = 0;
        quint64 readsWhenEventDelivered = 0;
        // Keep the queued callback scoped to this test without capturing the
        // CodeSyntax object in its own initializer (rejected by MSVC).
        QObject callbackContext;
        CodeSyntax syntax([&](quint64 line) {
            ++reads;
            if (reads == 1) {
                QTimer::singleShot(0, &callbackContext, [&] { readsWhenEventDelivered = reads; });
            }
            if (line == 500 || line == 99999) return QString("/* comment");
            if (line == 505 || line == 100002) return QString("*/ int outside = 2;");
            return QString("int marker = 1;");
        }, [] { return quint64{140100}; });
        syntax.setLanguage("cpp");
        syntax.formats(100001, false);
        QTRY_VERIFY_WITH_TIMEOUT(reads > 0, 1000);
        // Allow slower CI hosts to finish; responsiveness is checked by event
        // delivery below, independently of the machine's processing speed.
        QTRY_VERIFY_WITH_TIMEOUT(!syntax.formats(100001, false).isEmpty(), 60000);
        // Unrelated GUI events must run before the distant line is ready.
        QVERIFY(readsWhenEventDelivered > 0);
        QVERIFY(readsWhenEventDelivered < 100002);
        QCOMPARE(syntax.formats(100001, false).size(), 1);
        const auto comment = syntax.formats(100001, false).front().color;
        QTRY_VERIFY(!syntax.formats(100002, false).isEmpty());
        QVERIFY(syntax.formats(100002, false).back().color != comment);
        QTRY_VERIFY_WITH_TIMEOUT(!syntax.formats(140000, false).isEmpty(), 60000);
        // Revisit an older region after checkpoint eviction; the initial state
        // must still be available to reconstruct its opening comment.
        QTRY_VERIFY(!syntax.formats(501, false).isEmpty());
        QCOMPARE(syntax.formats(501, false).front().color, comment);
        // Revisit a line before the boundary using the saved multiline state.
        QTRY_VERIFY(!syntax.formats(99999, false).isEmpty());
        QCOMPARE(syntax.formats(99999, false).front().color, comment);
    }
    void randomJump()
    {
        QStringList lines;
        for ( int i = 0; i < 5000; ++i )
            lines.append( "int n = 1;" );
        lines[ 1023 ] = "/*";
        lines[ 4500 ] = "*/";
        CodeSyntax syntax( [ & ]( quint64 i ) { return lines.at( qsizetype( i ) ); },
                           [ & ] { return quint64( lines.size() ); } );
        syntax.setLanguage( "cpp" );
        QTRY_VERIFY( !syntax.formats( 4400, false ).isEmpty() );
        const auto comment = syntax.formats( 4400, false ).front().color;
        QTRY_VERIFY( !syntax.formats( 2000, false ).isEmpty() );
        QCOMPARE( syntax.formats( 2000, false ).front().color, comment );
        QTRY_VERIFY( !syntax.formats( 4999, false ).isEmpty() );
        QVERIFY( syntax.formats( 4999, false ).front().color != comment );
    }
};
QTEST_GUILESS_MAIN( SyntaxHighlightTest )
#include "syntaxhighlighttest.moc"
