#include <QtTest>
#include "../../testsupport/canonicaltemporarydir.h"
#include <QLabel>
#include <QDialog>
#include <QComboBox>
#include <QPlainTextEdit>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QTreeWidget>
#include <QPushButton>
#include <QTimer>
#include <QScrollBar>
#include <QStatusBar>
#include <QFile>
#include <QScopeGuard>
#include <QToolButton>
#include "abstractlogview.h"
#include "codesyntax.h"
#include "configuration.h"
#include "logdata.h"
#include "highlighterset.h"
#include "quickfindpattern.h"
#include "storagecontext.h"
#include "filteredview.h"
#include "mainwindow.h"
#include "crawlerwidget.h"
#include "logmainview.h"
#include "session.h"

struct TextCacheCrawlerAccess {};
template <> struct CrawlerWidget::access_by<TextCacheCrawlerAccess> {
    static bool loaded(const CrawlerWidget& crawler) { return !crawler.loadingInProgress_; }
    static auto matches(const CrawlerWidget& crawler) { return crawler.nbMatches_.get(); }
};
using CrawlerAccess = CrawlerWidget::access_by<TextCacheCrawlerAccess>;

// Exercise the real shared renderer and real file-backed data without a main window.
class CacheView final : public AbstractLogView {
public:
    CacheView(const LogData* data, const QuickFindPattern* pattern)
        : AbstractLogView(data, pattern) {}
protected:
    AbstractLogData::LineType lineType(LineNumber) const override {
        return AbstractLogData::LineTypeFlags::Plain;
    }
};

class TextCacheTest final : public QObject {
    Q_OBJECT
    CanonicalTemporaryDir root_;
    std::unique_ptr<LogData> data_;
    QuickFindPattern pattern_;
    std::unique_ptr<AbstractLogView> view_;
    std::unique_ptr<LogFilteredData> filtered_;
    QString file_;

    QImage frame() {
        QApplication::processEvents();
        view_->viewport()->repaint();
        return view_->viewport()->grab().toImage();
    }
    void matchesFull() {
        const auto actual = frame();
        view_->forceRefresh();
        const auto expected = frame();
        if (actual != expected) {
            QRect delta;
            int count = 0;
            for (int y = 0; y < expected.height(); ++y)
                for (int x = 0; x < expected.width(); ++x)
                    if (actual.pixel(x, y) != expected.pixel(x, y)) {
                        delta |= QRect(x, y, 1, 1); ++count;
                    }
            qInfo() << QTest::currentTestFunction() << "pixel difference" << count << delta;
        }
        QCOMPARE(actual, expected);
    }
    void scrollSequence() {
        const QList<int> positions{101, 102, 99, 103, 110, 109, 108, 107, 106, 105, 100};
        QList<QImage> reference;
        for (int p : positions) {
            view_->verticalScrollBar()->setValue(p);
            view_->forceRefresh();
            reference.append(frame());
        }
        view_->verticalScrollBar()->setValue(100);
        view_->forceRefresh();
        frame();
        for (int i = 0; i < positions.size(); ++i) {
            view_->verticalScrollBar()->setValue(positions[i]);
            QCOMPARE(frame(), reference[i]);
        }
    }
private Q_SLOTS:
    void initTestCase() {
        QVERIFY(root_.isValid());
        QVERIFY(StorageContext::install({StorageMode::CustomDirectory, root_.path(),
            root_.filePath("storage.ini"), true}));
        auto& config = Configuration::getSynced();
        config.setUseTextWrap(false);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        // Match the other file-backed UI tests: rapid fixture writes can be
        // coalesced or missed by the native watcher. Exercise polling too.
        config.setPollingEnabled(true);
        config.setPollIntervalMs(1000);
#endif
        HighlighterSetCollection::getSynced();
    }
    void init() {
        file_ = root_.filePath("cache.log");
        QFile file(file_);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        for (int i = 0; i < 500; ++i)
            file.write(QString("row %1 ERROR marker\t%2 中文日志\n")
                .arg(i, 4, 10, QLatin1Char('0')).arg(QString(180, QLatin1Char('x'))).toUtf8());
        file.close();
        data_ = std::make_unique<LogData>();
        QSignalSpy loaded(data_.get(), &LogData::loadingFinished);
        data_->attachFile(file_);
        QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 10000);
        data_->setDisplayEncoding("UTF-8");
        pattern_.changeSearchPattern("");
        view_ = std::make_unique<CacheView>(data_.get(), &pattern_);
        view_->resize(900, 510);
        view_->updateFont(QFont("Consolas", 10));
        view_->updateData();
        view_->setLineNumbersVisible(true);
        view_->show();
        QVERIFY(QTest::qWaitForWindowExposed(view_.get()));
        view_->verticalScrollBar()->setValue(100);
        view_->forceRefresh();
        frame();
    }
    void cleanup() {
        view_.reset();
        filtered_.reset();
        data_.reset();
    }
    void syntaxRenderingAndOverlayPriority() {
        CodeSyntax syntax([&](quint64 line) { return data_->getLineString(LineNumber{line}); },
                          [&] { return quint64(data_->getNbLine().get()); });
        const auto plain = frame();
        view_->setCodeSyntax(&syntax);
        syntax.setLanguage("cpp");
        QTRY_VERIFY(!syntax.formats(100, false).isEmpty());
        QTRY_VERIFY(frame() != plain);
        // Compare stable cached frames after all rows in this scroll range
        // have completed their asynchronous syntax pass.
        for (quint64 line = 99; line < 180; ++line) {
            QTRY_VERIFY(!syntax.formats(line, false).isEmpty());
        }
        scrollSequence();
        view_->selectAll();
        const auto selected = frame();
        syntax.setLanguage("plain");
        QCOMPARE(frame(), selected);
        syntax.setLanguage("cpp");
        QTRY_VERIFY(!syntax.formats(100, false).isEmpty());
        QCOMPARE(frame(), selected);
    }
    void syntaxUsesOriginalFilteredState() {
        view_.reset();
        QFile file(file_);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("/* hidden opener\nint ERROR = 1;\n*/\nint ERROR = 2;\n");
        file.close();
        QSignalSpy loaded(data_.get(), &LogData::loadingFinished);
        data_->reload();
        QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 10000);
        data_->setDisplayEncoding("UTF-8");
        CodeSyntax syntax([&](quint64 line) { return data_->getLineString(LineNumber{line}); },
                          [&] { return quint64(data_->getNbLine().get()); });
        syntax.setLanguage("cpp");
        filtered_ = std::make_unique<LogFilteredData>(data_.get());
        filtered_->runSearch(RegularExpressionPattern("ERROR", true, false, false, true));
        QTRY_COMPARE_WITH_TIMEOUT(filtered_->getNbMatches().get(), 2, 10000);
        view_ = std::make_unique<FilteredView>(filtered_.get(), &pattern_);
        view_->resize(900, 510);
        view_->setCodeSyntax(&syntax);
        view_->updateFont(QFont("Consolas", 12));
        view_->updateData();
        view_->show();
        QTRY_VERIFY(!syntax.formats(1, false).isEmpty());
        const auto comment = syntax.formats(1, view_->palette().color(QPalette::Base).lightness() < 128).front().color;
        const auto hasCommentColor = [&] {
            const auto img = frame();
            for (int y = 0; y < QFontMetrics(view_->font()).height(); ++y)
                for (int x = 0; x < img.width(); ++x)
                    if (img.pixelColor(x, y) == comment) return true;
            return false;
        };
        QTRY_VERIFY(hasCommentColor());
        matchesFull();
        syntax.setLanguage("plain");
        QVERIFY(!hasCommentColor());
    }
    void syntaxPreviewRetainsCompleteLinesWithinBudget() {
        const auto path = root_.filePath("long-records.log");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray record = "INFO " + QByteArray(3000, 'x') + "\n";
        for (int i = 0; i < 32; ++i) file.write(record);
        file.close();
        MainWindow window{WindowSession{std::make_shared<Session>(), "syntax-preview", 0}};
        window.loadFileNonInteractive(path);
        auto* document = window.findChild<CrawlerWidget*>();
        QVERIFY(document);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*document), 10000);
        const auto preview = document->syntaxPreview();
        QVERIFY(!preview.isEmpty());
        QVERIFY(preview.size() < 32);
        QCOMPARE(preview.first().toUtf8(), record.left(record.size() - 1));
        QVERIFY(preview.join('\n').toUtf8().size() <= 64 * 1024);
    }
    void syntaxBrowserEntryOpensDialog() {
        MainWindow window{WindowSession{std::make_shared<Session>(), "syntax-browser", 0}};
        window.loadFileNonInteractive(file_);
        auto* crawler = window.findChild<CrawlerWidget*>();
        QVERIFY(crawler);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*crawler), 10000);
        auto* action = window.findChild<QAction*>("configureSyntaxHighlightingAction");
        QVERIFY(action);
        action->trigger();
        auto* dialog = window.findChild<QDialog*>("syntaxHighlightingDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->isVisible());
        auto* filter = dialog->findChild<QLineEdit*>("syntaxSearchEdit");
        auto* tree = dialog->findChild<QTreeWidget*>("syntaxLanguageTree");
        QVERIFY(filter && tree);
        filter->setText("Logcat");
        QTreeWidgetItem* logcat = nullptr;
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->text(0).contains("Logcat", Qt::CaseInsensitive)
                && !(*it)->isHidden() && (*it)->childCount() == 0) logcat = *it;
        }
        QVERIFY(logcat);
        tree->setCurrentItem(logcat);
        // Selection is preview-only until the user applies it.
        QCOMPARE(crawler->syntaxLanguage(), QString("auto"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>("syntaxDialogButtons");
        QVERIFY(buttons);
        auto* apply = dialog->findChild<QPushButton*>("applySyntaxButton");
        QVERIFY(apply);
        apply->click();
        QTRY_COMPARE(crawler->syntaxDefinitionName(), QString("Logcat"));
        const auto selected = crawler->syntaxLanguage();
        action->trigger();
        dialog = window.findChild<QDialog*>("syntaxHighlightingDialog");
        QVERIFY(dialog);
        tree = dialog->findChild<QTreeWidget*>("syntaxLanguageTree");
        tree->setCurrentItem(tree->topLevelItem(1)); // preview plain text, then cancel
        dialog->reject();
        QCOMPARE(crawler->syntaxLanguage(), selected);
    }
    void syntaxThemesApplyToEveryWindowAndNewDocuments() {
        const auto previousLight = Configuration::get().syntaxLightTheme();
        const auto previousDark = Configuration::get().syntaxDarkTheme();
        const auto restore = qScopeGuard([&] {
            Configuration::get().setSyntaxLightTheme(previousLight);
            Configuration::get().setSyntaxDarkTheme(previousDark);
            Configuration::get().save();
        });
        Configuration::get().setSyntaxLightTheme({});
        Configuration::get().setSyntaxDarkTheme({});
        const auto jsonPath = root_.filePath("themes.json");
        QFile json(jsonPath);
        QVERIFY(json.open(QIODevice::WriteOnly));
        json.write("{\"name\": \"example\", \"ready\": true}\n");
        json.close();
        MainWindow first{WindowSession{std::make_shared<Session>(), "syntax-first", 0}};
        MainWindow second{WindowSession{std::make_shared<Session>(), "syntax-second", 0}};
        first.loadFileNonInteractive(jsonPath);
        second.loadFileNonInteractive(jsonPath);
        auto* document = first.findChild<CrawlerWidget*>();
        auto* background = second.findChild<CrawlerWidget*>();
        QVERIFY(document && background);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*document) && CrawlerAccess::loaded(*background), 10000);
        auto* firstSyntax = document->findChild<CodeSyntax*>();
        auto* secondSyntax = background->findChild<CodeSyntax*>();
        QVERIFY(firstSyntax && secondSyntax);
        QTRY_VERIFY(!firstSyntax->formats(0, false).isEmpty());
        const auto before = firstSyntax->formats(0, false).front().color;
        auto* action = first.findChild<QAction*>("configureSyntaxHighlightingAction");
        QVERIFY(action);
        action->trigger();
        auto* dialog = first.findChild<QDialog*>("syntaxHighlightingDialog");
        QVERIFY(dialog);
        auto* light = dialog->findChild<QComboBox*>("syntaxLightThemeCombo");
        auto* dark = dialog->findChild<QComboBox*>("syntaxDarkThemeCombo");
        auto* preview = dialog->findChild<QPlainTextEdit*>("syntaxPreview");
        QVERIFY(light && dark && preview);
        QVERIFY(light->findData("Solarized Light") > 0);
        QVERIFY(dark->findData("Dracula") > 0);
        light->setCurrentIndex(light->findData("Solarized Light"));
        dark->setCurrentIndex(dark->findData("Dracula"));
        QTRY_VERIFY(!preview->extraSelections().isEmpty());
        QCOMPARE(Configuration::get().syntaxLightTheme(), QString{});
        QCOMPARE(firstSyntax->formats(0, false).front().color, before);
        dialog->accept();
        QCOMPARE(Configuration::get().syntaxLightTheme(), QString("Solarized Light"));
        QCOMPARE(Configuration::get().syntaxDarkTheme(), QString("Dracula"));
        QTRY_VERIFY(!firstSyntax->formats(0, false).isEmpty());
        QTRY_VERIFY(!secondSyntax->formats(0, false).isEmpty());
        const auto after = firstSyntax->formats(0, false).front().color;
        QVERIFY(before != after);
        QCOMPARE(secondSyntax->formats(0, false).front().color, after);
        MainWindow third{WindowSession{std::make_shared<Session>(), "syntax-new", 0}};
        third.loadFileNonInteractive(jsonPath);
        auto* newDocument = third.findChild<CrawlerWidget*>();
        QVERIFY(newDocument);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*newDocument), 10000);
        auto* newSyntax = newDocument->findChild<CodeSyntax*>();
        QVERIFY(newSyntax);
        QTRY_VERIFY(!newSyntax->formats(0, false).isEmpty());
        QCOMPARE(newSyntax->formats(0, false).front().color, after);
    }
    void syntaxMenuControlsActiveDocument() {
        MainWindow window{WindowSession{std::make_shared<Session>(), "syntax-menu", 0}};
        window.loadFileNonInteractive(file_);
        auto* crawler = window.findChild<CrawlerWidget*>();
        QVERIFY(crawler);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*crawler), 10000);
        auto* menu = window.findChild<QMenu*>("syntaxHighlightingMenu");
        QVERIFY(menu);
        QVERIFY(menu->actions().size() < 20);
        QVERIFY(window.findChild<QAction*>("configureSyntaxHighlightingAction"));
        for (auto* action : menu->actions()) {
            if (!action->isCheckable()) continue;
            action->trigger();
            QCOMPARE(crawler->syntaxLanguage(), action->data().toString());
        }
    }
    void statusBarShowsDocumentInfo() {
        MainWindow window{WindowSession{std::make_shared<Session>(), "status-bar", 0}};
        window.loadFileNonInteractive(file_);
        auto* crawler = window.findChild<CrawlerWidget*>();
        QVERIFY(crawler);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*crawler), 10000);
        auto* statusBar = window.findChild<QStatusBar*>("mainStatusBar");
        auto* sizeField = window.findChild<QLabel*>("sizeField");
        auto* dateField = window.findChild<QLabel*>("dateField");
        auto* encodingField = window.findChild<QLabel*>("encodingField");
        auto* lineEndingField = window.findChild<QLabel*>("lineEndingField");
        auto* languageButton = window.findChild<QToolButton*>("languageButton");
        QVERIFY(statusBar);
        QVERIFY(sizeField && dateField && encodingField && lineEndingField && languageButton);
        // The info fields live in the status bar now, not the toolbar.
        QVERIFY(statusBar->isAncestorOf(sizeField));
        QVERIFY(statusBar->isAncestorOf(dateField));
        QVERIFY(statusBar->isAncestorOf(encodingField));
        QVERIFY(statusBar->isAncestorOf(lineEndingField));
        QVERIFY(statusBar->isAncestorOf(languageButton));
        QVERIFY(!sizeField->text().isEmpty());
        QVERIFY(!encodingField->text().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(lineEndingField->text(), QStringLiteral("LF"), 5000);
        // The auto language resolves the .log suffix to the Log File definition.
        QCOMPARE(crawler->syntaxLanguage(), QStringLiteral("auto"));
        QTRY_COMPARE_WITH_TIMEOUT(languageButton->text(), QStringLiteral("Log File (advanced)"),
                                  5000);
        // Picking a language from the status bar button updates the document.
        auto* menu = languageButton->menu();
        QVERIFY(menu);
        QAction* rustAction = nullptr;
        for (auto* action : menu->actions()) {
            if (action->data().toString() == QLatin1String("rust"))
                rustAction = action;
        }
        QVERIFY(rustAction);
        rustAction->trigger();
        QCOMPARE(crawler->syntaxLanguage(), QStringLiteral("rust"));
        QCOMPARE(languageButton->text(), QStringLiteral("Rust"));
    }
    void statusBarDetectsCrlf() {
        QFile file(file_);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("first\r\nsecond\r\nthird\r\n");
        file.close();
        MainWindow window{WindowSession{std::make_shared<Session>(), "status-bar-crlf", 0}};
        window.loadFileNonInteractive(file_);
        auto* crawler = window.findChild<CrawlerWidget*>();
        QVERIFY(crawler);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*crawler), 10000);
        auto* lineEndingField = window.findChild<QLabel*>("lineEndingField");
        QVERIFY(lineEndingField);
        QTRY_COMPARE_WITH_TIMEOUT(lineEndingField->text(), QStringLiteral("CRLF"), 5000);
    }
    void syntaxReadLimitUsesIndex() {
        const auto denied = data_->getLinesRaw(0_lnum, 1_lcount, 4);
        QVERIFY(denied.buffer.empty());
        QVERIFY(denied.endOfLines.empty());
        const auto accepted = data_->getLinesRaw(0_lnum, 1_lcount, 65536);
        QVERIFY(!accepted.buffer.empty());
        QCOMPARE(accepted.decodeLines().front(), data_->getLineString(0_lnum));
    }
    void lineNumberChangeInvalidatesExistingPixels() {
        view_->setLineNumbersVisible(false);
        matchesFull();
        view_->verticalScrollBar()->setValue(101);
        matchesFull();
    }
    void scrollingMatchesFullRendering() { scrollSequence(); }
    void clickingAfterReuseSelectsTheDisplayedLine() {
        scrollSequence();
        view_->verticalScrollBar()->setValue(103);
        frame();
        const QFontMetrics metrics(view_->font());
        QTest::mouseClick(view_->viewport(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(200, metrics.height() * 2 + metrics.height() / 2));
        QVERIFY(view_->getSelectedText().startsWith("row 0105 ERROR marker"));
        QVERIFY(view_->getSelectedText().contains(QString::fromUtf8("中文日志")));
    }
    void directFontChangeRebuildsGeometry() {
        const QFont font("Consolas", 14);
        view_->setFont(font);
        const auto actual = frame();
        view_->updateFont(font);
        QCOMPARE(actual, frame());
        scrollSequence();
    }
    void filteredResultsAndMarks() {
        view_.reset();
        filtered_ = std::make_unique<LogFilteredData>(data_.get());
        filtered_->runSearch(RegularExpressionPattern("ERROR", true, false, false, true));
        QTRY_COMPARE_WITH_TIMEOUT(filtered_->getNbMatches().get(), 500, 10000);
        view_ = std::make_unique<FilteredView>(filtered_.get(), &pattern_);
        view_->resize(900, 510);
        view_->updateFont(QFont("Consolas", 10));
        view_->updateData();
        view_->show();
        QVERIFY(QTest::qWaitForWindowExposed(view_.get()));
        scrollSequence();
        filtered_->addMark(105_lnum);
        view_->updateData();
        matchesFull();
        scrollSequence();
        filtered_->deleteMark(105_lnum);
        view_->updateData();
        matchesFull();
        filtered_->clearSearch();
        filtered_->runSearch(RegularExpressionPattern("row 01", true, false, false, true));
        QTRY_COMPARE_WITH_TIMEOUT(filtered_->getNbMatches().get(), 100, 10000);
        view_->updateData();
        matchesFull();
        view_->verticalScrollBar()->setValue(1);
        matchesFull();
        view_->verticalScrollBar()->setValue(2);
        matchesFull();
    }
    void changingSelectionWhileJumpingClearsOldPixels() {
        view_->selectAndDisplayLine(125_lnum);
        matchesFull();
        view_->selectAndDisplayLine(140_lnum);
        matchesFull();
        scrollSequence();
    }
    void quickFindClearingSelectionInvalidatesPixels() {
        const Portion selected(105_lnum, 9_lcol, 13_lcol);
        QVERIFY(QMetaObject::invokeMethod(view_.get(), "setQuickFindResult", Qt::DirectConnection,
                                          Q_ARG(bool, true), Q_ARG(Portion, selected)));
        QCOMPARE(view_->getSelectedText(), QString("ERROR"));
        matchesFull();
        QVERIFY(QMetaObject::invokeMethod(view_.get(), "setQuickFindResult", Qt::DirectConnection,
                                          Q_ARG(bool, false), Q_ARG(Portion, Portion{})));
        QCOMPARE(view_->getSelectedText(), QString());
        matchesFull();
        scrollSequence();
    }
    void searchProgressRefreshesMainViewBullets() {
        MainWindow window{WindowSession{std::make_shared<Session>(), "cache-search", 0}};
        window.resize(1000, 700);
        window.show();
        window.loadFileNonInteractive(file_);
        auto* crawler = window.findChild<CrawlerWidget*>();
        QVERIFY(crawler);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*crawler), 10000);
        auto* main = crawler->findChild<LogMainView*>();
        QVERIFY(main);
        main->verticalScrollBar()->setValue(100);
        const auto capture = [main] {
            QApplication::processEvents();
            main->viewport()->repaint();
            return main->viewport()->grab().toImage();
        };
        const auto before = capture();
        auto* edit = crawler->findChild<QComboBox*>("mainSearchEdit");
        auto* button = crawler->findChild<QToolButton*>("mainSearchButton");
        QVERIFY(edit && button);
        edit->setCurrentText("ERROR");
        button->click();
        // Cache the pending-search frame before queued results update the bullets.
        main->viewport()->repaint();
        QTRY_COMPARE_WITH_TIMEOUT(CrawlerAccess::matches(*crawler), 500, 10000);
        const auto actual = capture();
        main->forceRefresh();
        const auto expected = capture();
        QVERIFY(before != expected);
        QCOMPARE(actual, expected);
    }
    void highlightsBeyondHundredThousandLines_data() {
        QTest::addColumn<bool>("appendAfterSearch");
        QTest::addColumn<QString>("suffix");
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("loaded-code") << false << QString("cpp") << QByteArray("int marker = 42;\n");
        QTest::newRow("growing-log") << true << QString("log")
            << QByteArray("2026-11-30 10:00:00 ERROR marker 42\n");
    }
    void highlightsBeyondHundredThousandLines() {
        QFETCH(bool, appendAfterSearch);
        QFETCH(QString, suffix);
        QFETCH(QByteArray, content);
        auto& config = Configuration::get();
        const auto enabled = config.mainSearchHighlight();
        const auto color = config.mainSearchBackColor();
        const auto variate = config.variateMainSearchHighlight();
        const auto restore = qScopeGuard([&] {
            config.setEnableMainSearchHighlight(enabled);
            config.setMainSearchBackColor(color);
            config.setVariateMainSearchHighlight(variate);
        });
        const QColor highlightColor("#f4cd13");
        config.setEnableMainSearchHighlight(true);
        config.setVariateMainSearchHighlight(false);
        config.setMainSearchBackColor(highlightColor);
        const auto largeFile = root_.filePath("large." + suffix);
        QFile file(largeFile);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const int initialLines = appendAfterSearch ? 100000 : 100100;
        for (int i = 0; i < initialLines; ++i)
            file.write(content);
        file.close();
        MainWindow window{WindowSession{std::make_shared<Session>(), "large-highlight", 0}};
        window.resize(1000, 700);
        window.show();
        window.loadFileNonInteractive(largeFile);
        auto* crawler = window.findChild<CrawlerWidget*>();
        QVERIFY(crawler);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*crawler), 10000);
        auto* main = crawler->findChild<LogMainView*>();
        auto* filtered = crawler->findChild<FilteredView*>();
        auto* edit = crawler->findChild<QComboBox*>("mainSearchEdit");
        auto* search = crawler->findChild<QToolButton*>("mainSearchButton");
        auto* combination = crawler->findChild<QToolButton*>("booleanButton");
        auto* regex = crawler->findChild<QToolButton*>("useRegexpButton");
        auto* syntax = crawler->findChild<CodeSyntax*>();
        auto* refresh = crawler->findChild<QToolButton*>("searchRefreshButton");
        QVERIFY(main && filtered && edit && search && combination && regex && syntax && refresh);
        refresh->setChecked(true);
        regex->setChecked(false);
        combination->setChecked(true);
        edit->setCurrentText("\"marker\" and not(\"missing\")");
        search->click();
        QTRY_COMPARE_WITH_TIMEOUT(CrawlerAccess::matches(*crawler), initialLines, 10000);
        if (appendAfterSearch) {
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Append));
            for (int i = initialLines; i < 100100; ++i)
                file.write(content);
            file.close();
            QTRY_COMPARE_WITH_TIMEOUT(CrawlerAccess::matches(*crawler), 100100, 15000);
        }
        const auto containsColor = [](AbstractLogView* view, const QColor& expected) {
            QApplication::processEvents();
            view->viewport()->repaint();
            const auto image = view->viewport()->grab().toImage();
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y) == expected) return true;
            return false;
        };
        for (auto* view : QList<AbstractLogView*>{main, filtered}) {
            for (int line : {99998, 100000, 100050}) {
                view->verticalScrollBar()->setValue(line);
                QTRY_VERIFY(containsColor(view, highlightColor));
                const bool dark = view->palette().color(QPalette::Base).lightness() < 128;
                QTRY_VERIFY_WITH_TIMEOUT(!syntax->formats(static_cast<quint64>(line), dark).isEmpty(), 60000);
                const auto syntaxColor = syntax->formats(static_cast<quint64>(line), dark).front().color;
                QTRY_VERIFY_WITH_TIMEOUT(containsColor(view, syntaxColor), 60000);
            }
        }
    }
    void combinedSearchHighlights_data() {
        QTest::addColumn<QString>("expression");
        QTest::addColumn<QString>("visiblePattern");
        QTest::addColumn<bool>("plainText");
        QTest::newRow("and-exclude") << QString("\"ERROR\" and not(\"missing\")") << QString("ERROR") << true;
        QTest::newRow("or") << QString("\"ERROR\" or \"marker\"") << QString("ERROR|marker") << true;
        QTest::newRow("failed-branch") << QString("(\"ERROR\" and \"missing\") or \"marker\"") << QString("marker") << true;
        QTest::newRow("rejected-line") << QString("\"ERROR\" and not(\"marker\")") << QString() << true;
        QTest::newRow("only-exclusion") << QString("not(\"missing\")") << QString() << true;
        QTest::newRow("double-not") << QString("not(not(\"ERROR\"))") << QString("ERROR") << true;
        QTest::newRow("symbols") << QString("\"ERROR\" & !(\"missing\")") << QString("ERROR") << true;
        QTest::newRow("regex") << QString("\"ERR.R\" and not(\"miss.*\")") << QString("ERR.R") << false;
    }
    void combinedSearchHighlights() {
        QFETCH(QString, expression);
        QFETCH(QString, visiblePattern);
        QFETCH(bool, plainText);
        auto& config = Configuration::get();
        const auto enabled = config.mainSearchHighlight();
        const auto color = config.mainSearchBackColor();
        const auto restore = qScopeGuard([&] {
            config.setEnableMainSearchHighlight(enabled);
            config.setMainSearchBackColor(color);
        });
        config.setEnableMainSearchHighlight(true);
        config.setMainSearchBackColor(QColor("#ffdc00"));
        view_->setSearchPattern(RegularExpressionPattern(visiblePattern, true, false, false, false));
        const auto expected = frame();
        view_->setSearchPattern(RegularExpressionPattern(expression, true, false, true, plainText));
        QCOMPARE(frame(), expected);
        scrollSequence();
    }
    void captureGroupsDoNotNarrowMainSearchHighlights_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<bool>("combined");
        QTest::newRow("optional") << QString("(missing)?ERROR") << false;
        QTest::newRow("partial") << QString("ERR(OR)") << false;
        QTest::newRow("combined") << QString(R"("(missing)?ERROR" or "absent")") << true;
    }
    void captureGroupsDoNotNarrowMainSearchHighlights() {
        QFETCH(QString, query);
        QFETCH(bool, combined);
        auto& config = Configuration::get();
        const auto original = config;
        const auto restore = qScopeGuard([&] { config = original; });
        config.setEnableMainSearchHighlight(true);
        config.setVariateMainSearchHighlight(false);
        view_->setSearchPattern(RegularExpressionPattern("ERROR", true, false, false, true));
        const auto expected = frame();
        view_->setSearchPattern(RegularExpressionPattern(query, true, false, combined, false));
        QCOMPARE(frame(), expected);
        Highlighter custom("ERR(OR)", false, true, Qt::black, Qt::yellow);
        klogg::vector<HighlightedMatch> matches;
        QVERIFY(custom.matchLine("ERROR", matches));
        QCOMPARE(matches.size(), size_t(1));
        QCOMPARE(matches.front().startColumn().get(), 3);
        QCOMPARE(matches.front().size().get(), 2);
    }
    void wholeWordHighlights_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("combined");
        QTest::newRow("whole") << QString("ERROR") << QString("ERROR") << false;
        QTest::newRow("substring") << QString("ERR") << QString() << false;
        QTest::newRow("combined-whole") << QString(R"("ERROR" and not("mark"))") << QString("ERROR") << true;
        QTest::newRow("combined-substring") << QString(R"("ERR" or "mark")") << QString() << true;
        QTest::newRow("unicode") << QString("中文") << QString() << false;
    }
    void wholeWordHighlights() {
        QFETCH(QString, query);
        QFETCH(QString, expected);
        QFETCH(bool, combined);
        auto& config = Configuration::get();
        const auto enabled = config.mainSearchHighlight();
        const auto restore = qScopeGuard([&] { config.setEnableMainSearchHighlight(enabled); });
        config.setEnableMainSearchHighlight(true);
        view_->setSearchPattern(RegularExpressionPattern(expected, true, false, false, true));
        const auto expectedFrame = frame();
        RegularExpressionPattern pattern(query, true, false, combined, true);
        pattern.isWholeWord = true;
        view_->setSearchPattern(pattern);
        QCOMPARE(frame(), expectedFrame);
    }
    void combinedHighlightSettingRefreshesBothViewsAndClears() {
        auto& config = Configuration::get();
        const auto enabled = config.mainSearchHighlight();
        const auto color = config.mainSearchBackColor();
        const auto restore = qScopeGuard([&] {
            config.setEnableMainSearchHighlight(enabled);
            config.setMainSearchBackColor(color);
        });
        const QColor highlightColor("#f4cd13");
        config.setEnableMainSearchHighlight(false);
        config.setMainSearchBackColor(highlightColor);
        MainWindow window{WindowSession{std::make_shared<Session>(), "combined-highlight", 0}};
        window.resize(1000, 700);
        window.show();
        window.loadFileNonInteractive(file_);
        auto* crawler = window.findChild<CrawlerWidget*>();
        QVERIFY(crawler);
        QTRY_VERIFY_WITH_TIMEOUT(CrawlerAccess::loaded(*crawler), 10000);
        auto* main = crawler->findChild<LogMainView*>();
        auto* filtered = crawler->findChild<FilteredView*>();
        auto* edit = crawler->findChild<QComboBox*>("mainSearchEdit");
        auto* search = crawler->findChild<QToolButton*>("mainSearchButton");
        auto* clear = crawler->findChild<QToolButton*>("clearSearchButton");
        auto* combination = crawler->findChild<QToolButton*>("booleanButton");
        auto* regex = crawler->findChild<QToolButton*>("useRegexpButton");
        QVERIFY(main && filtered && edit && search && clear && combination && regex);
        regex->setChecked(false);
        combination->setChecked(true);
        edit->setCurrentText("\"ERROR\" and not(\"missing\")");
        search->click();
        QTRY_COMPARE_WITH_TIMEOUT(CrawlerAccess::matches(*crawler), 500, 10000);
        const auto hasHighlight = [&](AbstractLogView* view) {
            QApplication::processEvents();
            view->viewport()->repaint();
            const auto image = view->viewport()->grab().toImage();
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y) == highlightColor) return true;
            return false;
        };
        QVERIFY(!hasHighlight(main));
        QVERIFY(!hasHighlight(filtered));
        config.setEnableMainSearchHighlight(true);
        crawler->applyConfiguration();
        QTRY_VERIFY(hasHighlight(main));
        QTRY_VERIFY(hasHighlight(filtered));
        config.setEnableMainSearchHighlight(false);
        crawler->applyConfiguration();
        QTRY_VERIFY(!hasHighlight(main));
        QTRY_VERIFY(!hasHighlight(filtered));
        config.setEnableMainSearchHighlight(true);
        crawler->applyConfiguration();
        QTRY_VERIFY(hasHighlight(main));
        clear->click();
        QTRY_VERIFY(edit->currentText().isEmpty());
        QTRY_VERIFY(!hasHighlight(main));
        QTRY_VERIFY(!hasHighlight(filtered));
    }
    void highlighterChangeAndPartialSelection() {
        view_->setSearchPattern(RegularExpressionPattern("ERROR", true, false, false, true));
        matchesFull();
        pattern_.changeSearchPattern("marker");
        matchesFull();
        const QFontMetrics metrics(view_->font());
        const int digit = metrics.horizontalAdvance(QLatin1Char('0'));
        const int textStart = 11 + 1 + 6 + 3 * digit + 1;
        QTest::mouseDClick(view_->viewport(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(textStart + 11 * digit, metrics.height() / 2));
        QVERIFY(view_->isPartialSelection());
        QCOMPARE(view_->getSelectedText(), QString("ERROR"));
        matchesFull();
        scrollSequence();
        QCOMPARE(view_->getSelectedText(), QString("ERROR"));
    }
    void paletteFontSizeAndWrapChanges() {
        auto palette = view_->palette();
        palette.setColor(QPalette::Base, QColor("#ffffff"));
        palette.setColor(QPalette::Window, QColor("#f0f0f0"));
        palette.setColor(QPalette::Text, QColor("#101010"));
        view_->setPalette(palette);
        qInfo("checking palette");
        matchesFull();
        scrollSequence();
        view_->updateFont(QFont("Consolas", 12));
        qInfo("checking font");
        matchesFull();
        scrollSequence();
        view_->resize(760, 435);
        QApplication::processEvents();
        qInfo("checking resize");
        matchesFull();
        scrollSequence();
        view_->horizontalScrollBar()->setValue(7);
        qInfo("checking horizontal");
        matchesFull();
        scrollSequence();
        view_->textWrapSet(true);
        qInfo("checking wrap on");
        matchesFull();
        scrollSequence();
        view_->textWrapSet(false);
        qInfo("checking wrap off");
        matchesFull();
        scrollSequence();
    }
    void fileReloadAndEndOfFile() {
        QFile file(file_);
        QVERIFY(file.open(QIODevice::Append));
        file.write("appended ERROR line\n");
        file.close();
        QSignalSpy loaded(data_.get(), &LogData::loadingFinished);
        data_->reload();
        QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 10000);
        view_->updateData();
        matchesFull();
        scrollSequence();
        view_->verticalScrollBar()->setValue(view_->verticalScrollBar()->maximum());
        matchesFull();
        view_->verticalScrollBar()->setValue(view_->verticalScrollBar()->maximum() - 1);
        matchesFull();
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("short ERROR file\n");
        file.close();
        loaded.clear();
        data_->reload();
        QTRY_VERIFY_WITH_TIMEOUT(!loaded.isEmpty(), 10000);
        view_->updateData();
        matchesFull();
    }
};

QTEST_MAIN(TextCacheTest)
#include "textcachetest.moc"
