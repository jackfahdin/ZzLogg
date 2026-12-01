// SPDX-License-Identifier: GPL-3.0-or-later
#include "syntaxhighlightingdialog.h"
#include "codesyntax.h"
#include "configuration.h"
#include <ZzFluentUI/ZzPushButton.h>
#include <ZzFluentUI/ZzControlAppearance.h>

#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QMap>
#include <QTextCursor>
#include <QSignalBlocker>
#include <QScreen>
#include <QSplitter>
#include <QTextBlock>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace {
constexpr int KeyRole = Qt::UserRole;
constexpr int SearchRole = Qt::UserRole + 1;
const char* const sectionNames[] = {
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "3D"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Assembler"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Configuration"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Database"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Hardware"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Markup"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Other"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Scientific"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Scripts"),
    QT_TRANSLATE_NOOP("SyntaxHighlightingDialog", "Sources")
};
}

SyntaxHighlightingDialog::SyntaxHighlightingDialog(
    const QString& language, const QString& fileName, const QStringList& sample, QWidget* parent)
    : QDialog(parent), language_(language), fileName_(fileName), fileSample_(sample)
{
    setObjectName(QStringLiteral("syntaxHighlightingDialog"));
    const auto available = screen()->availableGeometry();
    resize(qMin(900, available.width() - 48), qMin(600, available.height() - 80));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);
    heading_ = new QLabel(this);
    heading_->setWordWrap(true);
    layout->addWidget(heading_);
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    auto* left = new QWidget(splitter);
    auto* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    search_ = new QLineEdit(left);
    search_->setObjectName(QStringLiteral("syntaxSearchEdit"));
    search_->setClearButtonEnabled(true);
    leftLayout->addWidget(search_);
    languages_ = new QTreeWidget(left);
    languages_->setObjectName(QStringLiteral("syntaxLanguageTree"));
    languages_->setHeaderHidden(true);
    languages_->setUniformRowHeights(true);
    languages_->setMinimumWidth(230);
    leftLayout->addWidget(languages_, 1);
    resultLabel_ = new QLabel(left);
    leftLayout->addWidget(resultLabel_);
    auto* right = new QWidget(splitter);
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(8, 0, 0, 0);
    selectedLabel_ = new QLabel(right);
    QFont headingFont = selectedLabel_->font();
    headingFont.setBold(true);
    selectedLabel_->setFont(headingFont);
    rightLayout->addWidget(selectedLabel_);
    auto* themeLayout = new QFormLayout;
    lightTheme_ = new QComboBox(right);
    lightTheme_->setObjectName(QStringLiteral("syntaxLightThemeCombo"));
    darkTheme_ = new QComboBox(right);
    darkTheme_->setObjectName(QStringLiteral("syntaxDarkThemeCombo"));
    lightLabel_ = new QLabel(right);
    darkLabel_ = new QLabel(right);
    lightLabel_->setBuddy(lightTheme_);
    darkLabel_->setBuddy(darkTheme_);
    themeLayout->addRow(lightLabel_, lightTheme_);
    themeLayout->addRow(darkLabel_, darkTheme_);
    rightLayout->addLayout(themeLayout);
    auto* previewTools = new QHBoxLayout;
    previewLabel_ = new QLabel(right);
    previewTools->addWidget(previewLabel_);
    previewTools->addStretch();
    previewSource_ = new QComboBox(right);
    previewSource_->setObjectName(QStringLiteral("syntaxPreviewSource"));
    previewSource_->addItems({QString{}, QString{}});
    previewSource_->setCurrentIndex(fileSample_.isEmpty() ? 1 : 0);
    previewMode_ = new QComboBox(right);
    previewMode_->setObjectName(QStringLiteral("syntaxPreviewMode"));
    previewMode_->addItems({QString{}, QString{}});
    previewMode_->setCurrentIndex(palette().color(QPalette::Window).lightness() < 128 ? 1 : 0);
    previewTools->addWidget(previewSource_);
    previewTools->addWidget(previewMode_);
    rightLayout->addLayout(previewTools);
    preview_ = new QPlainTextEdit(right);
    preview_->setObjectName(QStringLiteral("syntaxPreview"));
    preview_->setReadOnly(true);
    preview_->setLineWrapMode(QPlainTextEdit::NoWrap);
    preview_->setFont(Configuration::get().mainFont());
    preview_->setMinimumWidth(320);
    rightLayout->addWidget(preview_, 1);
    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setSizes({300, 560});
    layout->addWidget(splitter, 1);

    auto* imports = new QHBoxLayout;
    importSyntax_ = new ZzFluentUI::ZzPushButton(this);
    importSyntax_->setObjectName(QStringLiteral("importSyntaxButton"));
    importTheme_ = new ZzFluentUI::ZzPushButton(this);
    importTheme_->setObjectName(QStringLiteral("importSyntaxThemeButton"));
    openDirectory_ = new ZzFluentUI::ZzPushButton(this);
    for (auto* button : {importSyntax_, importTheme_, openDirectory_}) {
        button->setAutoDefault(false);
        imports->addWidget(button);
    }
    imports->addStretch();
    layout->addLayout(imports);
    importStatus_ = new QLabel(this);
    importStatus_->setWordWrap(true);
    importStatus_->hide();
    layout->addWidget(importStatus_);
    buttons_ = new QDialogButtonBox(this);
    auto* apply = new ZzFluentUI::ZzPushButton(this);
    apply->setAppearance(ZzFluentUI::ZzButtonAppearance::Accent);
    apply->setDefault(true);
    apply->setObjectName(QStringLiteral("applySyntaxButton"));
    applyButton_ = apply;
    cancelButton_ = new ZzFluentUI::ZzPushButton(this);
    buttons_->addButton(applyButton_, QDialogButtonBox::AcceptRole);
    buttons_->addButton(cancelButton_, QDialogButtonBox::RejectRole);
    buttons_->setObjectName(QStringLiteral("syntaxDialogButtons"));
    layout->addWidget(buttons_);
    previewSyntax_ = new CodeSyntax([this](quint64 line) -> std::optional<QString> {
        if (line >= quint64(previewLines_.size())) return std::nullopt;
        return previewLines_.at(qsizetype(line));
    }, [this] { return quint64(previewLines_.size()); }, this);
    connect(previewSyntax_, &CodeSyntax::changed, this, &SyntaxHighlightingDialog::paintPreview, Qt::QueuedConnection);
    populateThemes(Configuration::get().syntaxLightTheme(), Configuration::get().syntaxDarkTheme());
    connect(search_, &QLineEdit::textChanged, this, &SyntaxHighlightingDialog::filterLanguages);
    connect(languages_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item || !item->data(0, KeyRole).isValid()) return;
        language_ = item->data(0, KeyRole).toString();
        updatePreview();
    });
    connect(languages_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (item && item->data(0, KeyRole).isValid()) accept();
    });
    connect(lightTheme_, &QComboBox::currentIndexChanged, this, [this] {
        previewMode_->setCurrentIndex(0);
        updatePreview();
    });
    connect(darkTheme_, &QComboBox::currentIndexChanged, this, [this] {
        previewMode_->setCurrentIndex(1);
        updatePreview();
    });
    connect(previewSource_, &QComboBox::currentIndexChanged, this, &SyntaxHighlightingDialog::updatePreview);
    connect(previewMode_, &QComboBox::currentIndexChanged, this, &SyntaxHighlightingDialog::paintPreview);
    connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(importSyntax_, &QPushButton::clicked, this, [this] { importResource(false); });
    connect(importTheme_, &QPushButton::clicked, this, [this] { importResource(true); });
    connect(openDirectory_, &QPushButton::clicked, this, [this] {
        const auto directory = CodeSyntax::resourceDirectory();
        if (!QDir().mkpath(directory)
            || !QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) {
            importStatus_->setText(tr("Unable to open the rules folder."));
            importStatus_->show();
        }
    });
    retranslateUi();
    search_->setFocus();
}

QString SyntaxHighlightingDialog::selectedLanguage() const { return language_; }
QString SyntaxHighlightingDialog::lightTheme() const { return lightTheme_->currentData().toString(); }
QString SyntaxHighlightingDialog::darkTheme() const { return darkTheme_->currentData().toString(); }

void SyntaxHighlightingDialog::populateThemes(const QString& light, const QString& dark)
{
    const QSignalBlocker lightBlock(lightTheme_), darkBlock(darkTheme_);
    lightTheme_->clear();
    darkTheme_->clear();
    lightTheme_->addItem(tr("Default"), QString{});
    darkTheme_->addItem(tr("Default"), QString{});
    for (const auto& theme : CodeSyntax::availableThemes()) {
        (theme.dark ? darkTheme_ : lightTheme_)->addItem(theme.name, theme.name);
    }
    lightTheme_->setCurrentIndex(qMax(0, lightTheme_->findData(light)));
    darkTheme_->setCurrentIndex(qMax(0, darkTheme_->findData(dark)));
}

void SyntaxHighlightingDialog::populateLanguages()
{
    const QSignalBlocker blocked(languages_);
    languages_->clear();
    QTreeWidgetItem* selected = nullptr;
    const auto addLanguage = [&](QTreeWidgetItem* parent, const QString& key,
                                 const QString& label, const QString& search) {
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(languages_);
        item->setText(0, label);
        item->setData(0, KeyRole, key);
        item->setData(0, SearchRole, search);
        item->setToolTip(0, search);
        if (key == language_) selected = item;
    };
    addLanguage(nullptr, "auto", tr("Automatic"), tr("Automatic"));
    addLanguage(nullptr, "plain", tr("Plain text"), tr("Plain text"));
    QMap<QString, QTreeWidgetItem*> sections;
    const auto definitions = CodeSyntax::availableLanguages();
    for (const auto& entry : definitions) {
        auto sectionName = entry.section.isEmpty() ? tr("Other") : entry.section;
        for (const auto* source : sectionNames) {
            if (entry.section == QLatin1String(source)) {
                sectionName = tr(source);
                break;
            }
        }
        auto*& section = sections[sectionName];
        if (!section) {
            section = new QTreeWidgetItem(languages_);
            section->setText(0, sectionName);
            section->setFlags(section->flags() & ~Qt::ItemIsSelectable);
            QFont font = section->font(0);
            font.setBold(true);
            section->setFont(0, font);
        }
        addLanguage(section, entry.key, entry.display,
                    entry.display + " " + entry.key + " " + entry.section + " " + sectionName + " " + entry.extensions.join(' '));
    }
    if (!selected) {
        selected = languages_->topLevelItem(0);
        language_ = QStringLiteral("auto");
    }
    languages_->setCurrentItem(selected);
    if (selected->parent()) selected->parent()->setExpanded(true);
    languages_->scrollToItem(selected);
    filterLanguages();
    updatePreview();
}

void SyntaxHighlightingDialog::filterLanguages()
{
    const auto text = search_->text().trimmed();
    int matches = 0;
    for (int i = 0; i < languages_->topLevelItemCount(); ++i) {
        auto* item = languages_->topLevelItem(i);
        if (item->data(0, KeyRole).isValid()) {
            item->setHidden(!text.isEmpty() && !item->data(0, SearchRole).toString().contains(text, Qt::CaseInsensitive));
            continue;
        }
        int visibleChildren = 0;
        for (int c = 0; c < item->childCount(); ++c) {
            auto* child = item->child(c);
            const bool visible = text.isEmpty() || child->data(0, SearchRole).toString().contains(text, Qt::CaseInsensitive);
            child->setHidden(!visible);
            if (visible) ++visibleChildren;
        }
        matches += visibleChildren;
        item->setHidden(visibleChildren == 0);
        if (!text.isEmpty()) item->setExpanded(true);
    }
    resultLabel_->setText(matches ? tr("%1 syntax definitions").arg(matches) : tr("No matching syntax definitions"));
}

QString SyntaxHighlightingDialog::exampleText() const
{
    const auto definition = previewSyntax_->definitionName();
    if (definition == "Logcat")
        return QStringLiteral("12-01 10:24:35.120  1520  1604 I Network: Connection established\n"
                              "12-01 10:24:35.140  1520  1604 D Network: retry=0, address=192.168.1.20\n"
                              "12-01 10:24:36.220  1520  1604 W Network: Request timed out\n"
                              "12-01 10:24:37.300  1520  1604 E AndroidRuntime: java.net.SocketTimeoutException\n"
                              "12-01 10:24:37.301  1520  1604 E AndroidRuntime:     at example.Client.connect(Client.java:42)");
    if (definition.contains("Log", Qt::CaseInsensitive) || (language_ == "auto" && definition.isEmpty()))
        return QStringLiteral("2026-12-01 10:24:35.120 INFO  Connection established\n"
                              "2026-12-01 10:24:35.140 DEBUG retry=0 address=192.168.1.20\n"
                              "2026-12-01 10:24:36.220 WARN  Request timed out (3000 ms)\n"
                              "2026-12-01 10:24:37.300 ERROR Connection failed: /var/log/service.log\n"
                              "2026-12-01 10:24:37.310 INFO  {\"ready\": true, \"count\": 42}");
    if (definition.contains("JSON")) return QStringLiteral("{\n  \"service\": \"example\",\n  \"ready\": true,\n  \"retry\": 3,\n  \"items\": [1, 2, null]\n}");
    if (definition == "Python") return QStringLiteral("# Read a message\nfrom pathlib import Path\n\ndef load_message(path: str):\n    text = Path(path).read_text()\n    return {\"message\": text, \"ready\": True}\n");
    if (definition == "Bash") return QStringLiteral("#!/bin/bash\n# Process log files\nfor file in /var/log/*.log; do\n    echo \"Reading $file\"\n    tail -n 20 \"$file\"\ndone\n");
    if (definition == "XML" || definition == "HTML") return QStringLiteral("<!-- Example document -->\n<service name=\"example\">\n  <message>Hello, world!</message>\n  <retry count=\"3\" />\n</service>\n");
    if (definition == "SQL") return QStringLiteral("-- Recent errors\nSELECT timestamp, message\nFROM events\nWHERE level = 'ERROR' AND retries > 3\nORDER BY timestamp DESC;\n");
    if (definition == "YAML") return QStringLiteral("# Service configuration\nservice: example\nready: true\nretry: 3\nitems:\n  - first\n  - second\n");
    if (definition == "Rust") return QStringLiteral("// Read a message\nfn main() {\n    let message = \"Hello, world!\";\n    let ready: bool = true;\n    println!(\"{} {}\", message, ready);\n}\n");
    if (definition == "JavaScript" || definition == "TypeScript") return QStringLiteral("// Load a message\nasync function loadMessage(url) {\n  const response = await fetch(url);\n  return { message: await response.text(), ready: true };\n}\n");
    if (definition == "C++" || definition == "C") return QStringLiteral("// Example\n#include <string>\n\nint main() {\n    const std::string message = \"Hello, world!\";\n    bool ready = true;\n    return ready ? 0 : 1;\n}\n");
    return {};
}

void SyntaxHighlightingDialog::updatePreview()
{
    previewSyntax_->setFileName(fileName_);
    previewSyntax_->setLanguage(language_);
    previewSyntax_->setThemes(lightTheme(), darkTheme());
    previewLines_ = previewSource_->currentIndex() == 0
        ? fileSample_ : exampleText().split('\n');
    preview_->setPlaceholderText(previewSource_->currentIndex() == 0
        ? tr("No file preview available.")
        : tr("No built-in example for this syntax. Select Current file to preview your content."));
    preview_->setPlainText(previewLines_.join('\n'));
    previewSyntax_->invalidate();
    selectedLabel_->setText(languages_->currentItem() ? languages_->currentItem()->text(0) : tr("Automatic"));
    paintPreview();
}

void SyntaxHighlightingDialog::paintPreview()
{
    const bool dark = previewMode_->currentIndex() == 1;
    auto colors = preview_->palette();
    colors.setColor(QPalette::Base, dark ? QColor("#202020") : QColor("#ffffff"));
    colors.setColor(QPalette::Text, dark ? QColor("#eeeeee") : QColor("#202020"));
    preview_->setPalette(colors);
    QList<QTextEdit::ExtraSelection> selections;
    for (qsizetype line = 0; line < previewLines_.size(); ++line) {
        const auto block = preview_->document()->findBlockByNumber(int(line));
        if (!block.isValid()) continue;
        for (const auto& span : previewSyntax_->formats(quint64(line), dark)) {
            if (span.offset < 0 || span.offset + span.length > block.length() - 1) continue;
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(block);
            selection.cursor.setPosition(block.position() + span.offset);
            selection.cursor.setPosition(block.position() + span.offset + span.length, QTextCursor::KeepAnchor);
            selection.format.setForeground(span.color);
            selections.append(selection);
        }
    }
    preview_->setExtraSelections(selections);
}

void SyntaxHighlightingDialog::importResource(bool theme)
{
    const auto path = QFileDialog::getOpenFileName(this,
        theme ? tr("Import color theme") : tr("Import syntax definition"), QString{},
        theme ? tr("Color themes (*.theme)") : tr("Syntax definitions (*.xml)"));
    if (path.isEmpty()) return;
    QString error;
    if (!CodeSyntax::importResource(path, theme, &error)) {
        importStatus_->setText(error);
        importStatus_->show();
        return;
    }
    populateThemes(lightTheme(), darkTheme());
    populateLanguages();
    importStatus_->setText(tr("Imported %1. It is now available in the lists above.").arg(QFileInfo(path).fileName()));
    importStatus_->show();
}

void SyntaxHighlightingDialog::retranslateUi()
{
    setWindowTitle(tr("Syntax highlighting"));
    heading_->setText(tr("Choose a syntax and preview its colors. Themes apply to all files; search and custom highlights take priority."));
    search_->setPlaceholderText(tr("Search languages, file extensions or categories…"));
    search_->setAccessibleName(tr("Search syntax definitions"));
    languages_->setAccessibleName(tr("Syntax definitions"));
    lightLabel_->setText(tr("Light interface"));
    darkLabel_->setText(tr("Dark interface"));
    previewLabel_->setText(tr("Preview"));
    previewSource_->setItemText(0, tr("Current file"));
    previewSource_->setItemText(1, tr("Example"));
    previewMode_->setItemText(0, tr("Light"));
    previewMode_->setItemText(1, tr("Dark"));
    previewSource_->setAccessibleName(tr("Preview content"));
    previewMode_->setAccessibleName(tr("Preview appearance"));
    importSyntax_->setText(tr("Import syntax…"));
    importTheme_->setText(tr("Import theme…"));
    openDirectory_->setText(tr("Open rules folder"));
    applyButton_->setText(tr("Apply"));
    cancelButton_->setText(tr("Cancel"));
    populateThemes(lightTheme(), darkTheme());
    populateLanguages();
}

void SyntaxHighlightingDialog::changeEvent(QEvent* event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) retranslateUi();
}
