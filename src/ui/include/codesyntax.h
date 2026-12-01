// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QObject>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>
#include <optional>

// Document-scoped syntax state. All access is on the GUI thread; parsing yields
// between small batches. Views query ORIGINAL file lines, even when filtered.
class CodeSyntax : public QObject {
    Q_OBJECT
public:
    struct Span {
        int offset;
        int length;
        QColor color;
    };
    using ReadLine = std::function<std::optional<QString>( quint64 )>;
    using LineCount = std::function<quint64()>;
    // Selectable language: stable key (persisted in sessions) and the display
    // name shown in menus. "auto" and "plain" are implied and not listed.
    struct LanguageEntry {
        QString key;
        QString display;
        QString section;
        QStringList extensions;
    };
    struct ThemeEntry {
        QString name;
        bool dark;
    };
    static QVector<LanguageEntry> availableLanguages();
    static QVector<ThemeEntry> availableThemes();
    static QString resourceDirectory();
    static bool importResource( const QString& filePath, bool theme, QString* error = nullptr );
    static void reloadDefinitions();
    void setThemes( const QString& light, const QString& dark );
    CodeSyntax( ReadLine readLine, LineCount lineCount, QObject* parent = nullptr );
    ~CodeSyntax() override;
    void setFileName( const QString& fileName );
    void setLanguage( const QString& language );
    QString language() const;
    QString definitionName() const;
    void invalidate();
    // Preserve states before the first possibly modified record.
    void invalidateFrom(quint64 firstChangedLine);
    QVector<Span> formats( quint64 line, bool dark );
    quint64 plainTextFrom() const;
Q_SIGNALS:
    void changed();

private:
    class Private;
    std::unique_ptr<Private> d;
    void chooseDefinition();
    void processBatch();
    void updateThemes();
};
