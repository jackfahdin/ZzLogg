#include "applicationlanguage.h"
#include "../../testsupport/canonicaltemporarydir.h"
#include "configuration.h"
#include "codesyntax.h"
#include "syntaxhighlightingdialog.h"
#include <QPlainTextEdit>
#include <QTreeWidget>
#include "crawlerwidget.h"
#include "documentworkspace.h"
#include "infoline.h"
#include "mainwindow.h"
#include "logmainview.h"
#include <QScrollBar>
#include <QStatusBar>
#include <QProgressBar>
#include "optionsdialog.h"
#include "highlightersdialog.h"
#include "predefinedfiltersdialog.h"
#include "predefinedfilterscombobox.h"
#include "qfnotifications.h"
#include "quickfindwidget.h"
#include "quickfind.h"
#include "recentfiles.h"
#include "regularexpression.h"
#include "downloader.h"
#include "storagevalidator.h"
#include "savedsearches.h"
#include "searchpanel.h"
#include "session.h"
#include "shortcuts.h"
#include "storagebootstrapdialog.h"
#include "storagecontext.h"
#include "storagelocationpage.h"
#include "tabbedcrawlerwidget.h"
#include <QToolTip>
#include <QTabBar>
#include <QHelpEvent>
#include "uithemecontext.h"
#include "windowchrome.h"
#include <ZzFluentUI/ZzFluentTitleBar.h>
#include <ZzFluentUI/ZzThemeController.h>
#include <ZzFluentUI/ZzFluentStyle.h>
#include <ZzFluentUI/ZzColorPickerButton.h>
#include <QScopeGuard>
#include <QStyle>

#include <QAction>
#include <QAbstractItemModel>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QElapsedTimer>
#include <chrono>
#include <filesystem>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QResource>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTranslator>
#include <QTabWidget>
#include <QtTest>
#include <QValidator>
#include <QScrollArea>
#include <QTextBrowser>
#include <QScreen>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

namespace {

ZzFluentUI::ZzThemeController& testTheme()
{
    static auto* theme = new ZzFluentUI::ZzThemeController(qApp);
    return *theme;
}

QMenuBar* commandMenuBar(MainWindow& window)
{
    auto* title = qobject_cast<ZzFluentUI::ZzFluentTitleBar*>(window.menuWidget());
    return title ? title->menuBar() : window.menuBar();
}

bool expectsNativeChrome()
{
#if defined(Q_OS_MACOS) && !defined(ZZLOGG_WINDOWKIT_FORCE_QT_CONTEXT)
    return QGuiApplication::platformName() != QStringLiteral("cocoa");
#else
    return false;
#endif
}

template <typename T>
T* child( QWidget& widget, const char* objectName )
{
    auto* result = widget.findChild<T*>( QString::fromLatin1( objectName ) );
    Q_ASSERT( result != nullptr );
    return result;
}

} // namespace

struct ApplicationTranslationCrawlerAccess {
};

template <>
struct CrawlerWidget::access_by<ApplicationTranslationCrawlerAccess> {
    static bool loadingFinished( const CrawlerWidget& crawler )
    {
        return !crawler.loadingInProgress_;
    }

    static void publishLoadingProgress( CrawlerWidget& crawler, int progress )
    {
        Q_EMIT crawler.logData_->loadingProgressed( progress );
    }

    static void publishLoadingFinished( CrawlerWidget& crawler, LoadingStatus status )
    {
        Q_EMIT crawler.logData_->loadingFinished( status );
    }

    static void publishActiveSearchProgress( CrawlerWidget& crawler, LinesCount matches,
                                             int progress )
    {
        crawler.searchState_.startSearch();
        crawler.searchPanel_->stopButton()->setEnabled( true );
        crawler.searchPanel_->stopButton()->show();
        crawler.searchPanel_->searchButton()->hide();
        crawler.searchPanel_->clearButton()->hide();
        Q_EMIT crawler.logFilteredData_->searchProgressed( matches, progress, 0_lnum );
    }

    static LogFilteredData* searchObject( const CrawlerWidget& crawler )
    {
        return crawler.logFilteredData_.get();
    }

    static int searchState( const CrawlerWidget& crawler )
    {
        return static_cast<int>( crawler.searchState_.getState() );
    }

    static QToolButton* stopButton( const CrawlerWidget& crawler )
    {
        return crawler.searchPanel_->stopButton();
    }

    static QToolButton* clearButton( const CrawlerWidget& crawler )
    {
        return crawler.searchPanel_->clearButton();
    }
};

using TranslationCrawlerAccess = CrawlerWidget::access_by<ApplicationTranslationCrawlerAccess>;

class ApplicationTranslationTest final : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void aboutDialogUpdatesLanguage()
    {
        auto* previousStyle = QApplication::style();
        const auto previousPalette = QApplication::palette();
        previousStyle->setParent(nullptr);
        auto& theme = testTheme();
        const auto previousMode = theme.mode();
        const auto restoreStyle = qScopeGuard([&] {
            theme.setMode(previousMode);
            QApplication::setStyle(previousStyle);
            QApplication::setPalette(previousPalette);
        });
        QApplication::setStyle(new ZzFluentUI::ZzFluentStyle(&theme));
        QCOMPARE(MainWindow::installLanguage("en"), 0);
        auto session = std::make_shared<Session>();
        MainWindow window(WindowSession(session, "about", 0), UiThemeContext{testTheme()});
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const auto cleanup = qScopeGuard([&] { dialog->reject(); });
            auto* description = dialog->findChild<QLabel*>("aboutDescription");
            QVERIFY(description);
            QVERIFY(description->text().contains("log"));
            QCOMPARE(MainWindow::installLanguage("zh_CN"), 0);
            QTRY_VERIFY(description->text().contains(QStringLiteral("日志")));
            QCOMPARE(MainWindow::installLanguage("zh_TW"), 0);
            QTRY_VERIFY(description->text().contains(QStringLiteral("日誌")));
            QVERIFY(dialog->height() <= dialog->screen()->availableGeometry().height());
            auto* close = dialog->findChild<QPushButton*>("aboutClose");
            QVERIFY(close && close->isVisible());
            QVERIFY(dialog->rect().contains(close->mapTo(dialog, close->rect().bottomRight())));
            const QString captureDir = QStringLiteral(ZZLOGG_UI_CAPTURE_DIR);
            QVERIFY(QDir().mkpath(captureDir));
            QVERIFY(dialog->grab().save(captureDir + "/about.png"));
            for (auto mode : {ZzFluentUI::ZzThemeMode::Light, ZzFluentUI::ZzThemeMode::Dark}) {
                theme.setMode(mode);
                QCoreApplication::processEvents();
                QVERIFY(dialog->grab().save(captureDir + (mode == ZzFluentUI::ZzThemeMode::Light
                    ? "/about-light.png" : "/about-dark.png")));
            }
            dialog->resize(440, 340);
            QCoreApplication::processEvents();
            QVERIFY(dialog->rect().contains(close->mapTo(dialog, close->rect().bottomRight())));
            QTest::mouseClick(close, Qt::LeftButton);
            QVERIFY(!dialog->isVisible());
        });
        QVERIFY(QMetaObject::invokeMethod(&window, "about", Qt::DirectConnection));
        QCOMPARE(MainWindow::installLanguage("en"), 0);
    }

    void documentationFollowsApplicationLanguage()
    {
        QCOMPARE(MainWindow::installLanguage("en"), 0);
        auto session = std::make_shared<Session>();
        MainWindow window(WindowSession(session, "documentation", 0), UiThemeContext{testTheme()});
        QVERIFY(QMetaObject::invokeMethod(&window, "documentation", Qt::DirectConnection));
        QPointer<QTextBrowser> browser;
        for (auto* top : QApplication::topLevelWidgets()) {
            if (auto* candidate = qobject_cast<QTextBrowser*>(top)) browser = candidate;
        }
        QVERIFY(browser);
        QCOMPARE(browser->parentWidget(), &window);
        QVERIFY(browser->width() <= browser->screen()->availableGeometry().width());
        QVERIFY(browser->height() <= browser->screen()->availableGeometry().height());
        QVERIFY(QMetaObject::invokeMethod(&window, "documentation", Qt::DirectConnection));
        QCOMPARE(window.findChildren<QTextBrowser*>("documentationWindow",
                 Qt::FindDirectChildrenOnly).size(), 1);
        const auto cleanup = qScopeGuard([&] { if (browser) browser->close(); });
        QVERIFY(browser->toPlainText().contains("Getting started", Qt::CaseInsensitive));
        QCOMPARE(MainWindow::installLanguage("zh_CN"), 0);
        QTRY_VERIFY(browser->toPlainText().contains(QStringLiteral("ZzLogg 使用手册")));
        QVERIFY(browser->toPlainText().contains("--data-dir <path>"));
        QVERIFY(!browser->toPlainText().contains("---"));
        browser->scrollToAnchor("getting-started");
        QVERIFY(browser->verticalScrollBar()->value() > 0);
        browser->verticalScrollBar()->setValue(0);
        const QString captureDir = QStringLiteral(ZZLOGG_UI_CAPTURE_DIR);
        QVERIFY(QDir().mkpath(captureDir));
        QVERIFY(browser->grab().save(captureDir + "/documentation-zh_CN.png"));
        const auto originalPalette = browser->palette();
        for (bool dark : {false, true}) {
            QPalette colors = originalPalette;
            colors.setColor(QPalette::Base, dark ? QColor("#202020") : QColor("#ffffff"));
            colors.setColor(QPalette::Text, dark ? QColor("#ffffff") : QColor("#202020"));
            browser->setPalette(colors);
            QCoreApplication::processEvents();
            browser->scrollToAnchor("command-line-options");
            QVERIFY(browser->toPlainText().contains("--data-dir <path>"));
            QVERIFY(browser->document()->defaultStyleSheet().contains(
                dark ? "#75bfff" : "#0064b4"));
            QVERIFY(browser->grab().save(captureDir
                + (dark ? "/documentation-dark.png" : "/documentation-light.png")));
        }
        browser->setPalette(originalPalette);
        QCOMPARE(MainWindow::installLanguage("zh_TW"), 0);
        QTRY_VERIFY(browser->toPlainText().contains(QStringLiteral("ZzLogg 使用手冊")));
        const auto traditional = browser->toPlainText();
        QCOMPARE(MainWindow::installLanguage("missing"), -1);
        QCoreApplication::processEvents();
        QCOMPARE(browser->toPlainText(), traditional);
        QCOMPARE(MainWindow::installLanguage("en"), 0);
        QTRY_VERIFY(browser->toPlainText().contains("Getting started", Qt::CaseInsensitive));
    }

    void preferencesKeepButtonsVisibleInSmallWindow_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<bool>("dark");
        QTest::newRow("english-light") << QString("en") << false;
        QTest::newRow("chinese-light") << QString("zh_CN") << false;
        QTest::newRow("english-dark") << QString("en") << true;
        QTest::newRow("chinese-dark") << QString("zh_CN") << true;
    }

    void preferencesKeepButtonsVisibleInSmallWindow()
    {
        QFETCH(QString, language);
        QFETCH(bool, dark);
        QCOMPARE(MainWindow::installLanguage(language), 0);
        const QString previousStyle = QApplication::style()->objectName();
        const auto previousPalette = QApplication::palette();
        const auto previousFluent = qApp->property("zzlogg.fluentUi");
        auto& theme = testTheme();
        const auto previousMode = theme.mode();
        auto restoreStyle = qScopeGuard([&] {
            QApplication::setStyle(previousStyle);
            QApplication::setPalette(previousPalette);
            qApp->setProperty("zzlogg.fluentUi", previousFluent);
            theme.setMode(previousMode);
        });
        theme.setMode(dark ? ZzFluentUI::ZzThemeMode::Dark : ZzFluentUI::ZzThemeMode::Light);
        qApp->setProperty("zzlogg.fluentUi", true);
        QApplication::setStyle(new ZzFluentUI::ZzFluentStyle(&theme));
        OptionsDialog dialog;
        dialog.show();
        QTest::qWait(50);
        QVERIFY(dialog.screen()->availableGeometry().contains(dialog.frameGeometry()));
        dialog.resize(640, 500);
        QCoreApplication::processEvents();
        QVERIFY(dialog.height() <= 500);
        auto* buttons = dialog.findChild<QDialogButtonBox*>("buttonBox");
        QVERIFY(buttons);
        const auto buttonPosition = buttons->mapTo(&dialog, QPoint{});
        QVERIFY(dialog.rect().contains(QRect(buttonPosition, buttons->size())));
        for (auto standard : {QDialogButtonBox::Ok, QDialogButtonBox::Cancel, QDialogButtonBox::Apply})
            QVERIFY(buttons->button(standard)->isVisible());
        auto* area = dialog.findChild<QScrollArea*>("preferencesScrollArea");
        QVERIFY(area);
        QVERIFY(area->verticalScrollBar()->maximum() > 0);
        auto* tabs = dialog.findChild<QTabWidget*>("tabWidget");
        QVERIFY(tabs);
        for (int i = 0; i < tabs->count(); ++i) {
            tabs->setCurrentIndex(i);
            QCoreApplication::processEvents();
            QCOMPARE(buttons->mapTo(&dialog, QPoint{}), buttonPosition);
        }
        area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
        QCoreApplication::processEvents();
        QCOMPARE(buttons->mapTo(&dialog, QPoint{}), buttonPosition);
        buttons->button(QDialogButtonBox::Cancel)->click();
        QVERIFY(!dialog.isVisible());
    }

    void removesTailResultAfterAppend_data()
    {
        QTest::addColumn<bool>("markedTail");
        QTest::newRow("unmarked-tail") << false;
        QTest::newRow("marked-tail") << true;
    }

    void removesTailResultAfterAppend()
    {
        QFETCH(bool, markedTail);
        QCOMPARE(MainWindow::installLanguage("en"), 0);
        // FSEvents reports canonical paths, including macOS /private/var.
        CanonicalTemporaryDir logs;
        QVERIFY(logs.isValid());
        QFile file(logs.filePath("tail.log"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("ERROR\nERROR"), qint64(11));
        file.close();
        auto session = std::make_shared<Session>();
        MainWindow window(WindowSession(session, "tail-removal", 0), UiThemeContext{testTheme()});
        window.show();
        window.loadFileNonInteractive(file.fileName());
        auto* tabs = window.findChild<TabbedCrawlerWidget*>("documentTabs");
        QVERIFY(tabs);
        QTRY_COMPARE(tabs->count(), 1);
        auto* crawler = qobject_cast<CrawlerWidget*>(tabs->currentWidget());
        QVERIFY(crawler);
        QTRY_VERIFY(TranslationCrawlerAccess::loadingFinished(*crawler));
        auto* panel = crawler->findChild<SearchPanel*>("searchPanel");
        QVERIFY(panel);
        panel->searchRefreshButton()->setChecked(true);
        panel->matchCaseButton()->setChecked(true);
        panel->useRegexpButton()->setChecked(false);
        panel->booleanButton()->setChecked(false);
        panel->inverseButton()->setChecked(true);
        panel->searchLineEdit()->setEditText("extra");
        panel->searchButton()->click();
        QTRY_COMPARE(window.findChild<QLabel*>("searchStatusLabel")->text(), QString("2 matches found"));
        auto* filtered = TranslationCrawlerAccess::searchObject(*crawler);
        QCOMPARE(filtered->getNbLine().get(), 2);
        if (markedTail)
            filtered->addMark(1_lnum);
        QSignalSpy reloaded(crawler, &CrawlerWidget::loadingFinished);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Append));
        QCOMPARE(file.write(" extra"), qint64(6));
        file.close();
        QTRY_VERIFY_WITH_TIMEOUT(!reloaded.isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window.findChild<QLabel*>("searchStatusLabel")->text(), QString("1 match found"), 10000);
        QCOMPARE(filtered->getNbMatches().get(), 1);
        filtered->setVisibility(LogFilteredData::VisibilityFlags::Matches);
        QCOMPARE(filtered->getNbLine().get(), 1);
        QCOMPARE(filtered->getLineString(0_lnum), QString("ERROR"));
        filtered->setVisibility(LogFilteredData::VisibilityFlags::Matches
                                | LogFilteredData::VisibilityFlags::Marks);
        QCOMPARE(filtered->getNbLine().get(), markedTail ? 2 : 1);
        QCOMPARE(filtered->getNbMarks().get(), markedTail ? 1 : 0);
        // A later matching line must be added normally after the stale tail is removed.
        reloaded.clear();
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Append));
        QCOMPARE(file.write("\nERROR\n"), qint64(7));
        file.close();
        QTRY_VERIFY_WITH_TIMEOUT(!reloaded.isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(window.findChild<QLabel*>("searchStatusLabel")->text(), QString("2 matches found"), 10000);
        QCOMPARE(filtered->getNbMatches().get(), 2);
        QCOMPARE(filtered->getNbLine().get(), markedTail ? 3 : 2);
    }

    void removingSearchMatchKeepsCountConsistent_data()
    {
        QTest::addColumn<bool>("drainResults");
        QTest::newRow("pending-results") << false;
        QTest::newRow("delivered-results") << true;
    }

    void removingSearchMatchKeepsCountConsistent()
    {
        QFETCH(bool, drainResults);
        SearchData data;
        SearchResultArray matches;
        matches.add(uint64_t{0});
        matches.add(uint64_t{2});
        data.addAll(LineLength{10}, matches, 2_lcount, 3_lcount);
        if (drainResults)
            data.takeCurrentResults();
        data.deleteMatch(2_lnum);
        QCOMPARE(data.getNbMatches().get(), 1);
        const auto removed = data.takeCurrentResults();
        QVERIFY(!removed.newMatches.contains(uint64_t{2}));
        QVERIFY(removed.removedMatches.contains(uint64_t{2}));
        QVERIFY(data.takeCurrentResults().removedMatches.isEmpty());
        data.deleteMatch(2_lnum);
        data.deleteMatch(1_lnum);
        QCOMPARE(data.getNbMatches().get(), 1);
        for (int i = 0; i < 3; ++i) {
            SearchResultArray tail;
            tail.add(uint64_t{2});
            data.addAll(LineLength{10}, tail, 1_lcount, 3_lcount);
            QCOMPARE(data.getNbMatches().get(), 2);
            const auto rescanned = data.takeCurrentResults();
            QVERIFY(rescanned.newMatches.contains(uint64_t{2}));
            if (i > 0)
                QVERIFY(rescanned.removedMatches.contains(uint64_t{2}));
            data.deleteMatch(2_lnum);
            QCOMPARE(data.getNbMatches().get(), 1);
        }
        data.clear();
        data.deleteMatch(0_lnum);
        QCOMPARE(data.getNbMatches().get(), 0);
        QVERIFY(data.takeCurrentResults().removedMatches.isEmpty());
    }

    void destroyingQuickFindCancelsQueuedNotification()
    {
        LogData data;
        auto* finder = new QuickFind(data);
        QSignalSpy delivered(finder, &QuickFind::notify);
        const QFNotification notification = QFNotificationInterrupted{};
        QVERIFY(QMetaObject::invokeMethod(finder, "sendNotification", Qt::DirectConnection,
                                         Q_ARG(QFNotification, notification)));
        // Pending notifications must belong to the finder, so its destruction cancels them.
        QCoreApplication::sendPostedEvents(finder, QEvent::MetaCall);
        QCOMPARE(delivered.count(), 1);
        QVERIFY(QMetaObject::invokeMethod(finder, "sendNotification", Qt::DirectConnection,
                                         Q_ARG(QFNotification, notification)));
        delete finder;
        QCoreApplication::processEvents();
        QCOMPARE(delivered.count(), 1);
    }

    void retiredShortcutOverridesDoNotReappearInPreferences()
    {
        auto& config = Configuration::get();
        const auto original = config.shortcuts();
        const auto restore = qScopeGuard([&] { config.setShortcuts(original); });
        auto overrides = original;
        const QStringList retired{ "mainwindow.scratchpad", "logview.send_selection_to_scratchpad",
                                   "logview.replace_scratchpad_with_selection" };
        for (const auto& action : retired)
            overrides[action.toStdString()] = {"Ctrl+Alt+O"};
        overrides[ShortcutAction::MainWindowOpenFile] = {"Ctrl+Alt+O"};
        config.setShortcuts(overrides);
        OptionsDialog dialog;
        auto* table = dialog.findChild<QTableWidget*>("shortcutsTable");
        QVERIFY(table);
        bool foundOpenFile = false;
        for (int row = 0; row < table->rowCount(); ++row) {
            const auto action = table->item(row, 0)->data(Qt::UserRole).toString();
            QVERIFY2(!retired.contains(action), qPrintable(action));
            if (action == QLatin1String(ShortcutAction::MainWindowOpenFile)) {
                auto* key = qobject_cast<KeySequencePresenter*>(table->cellWidget(row, 1));
                QVERIFY(key);
                QCOMPARE(QKeySequence(key->keySequence(), QKeySequence::NativeText),
                         QKeySequence(QStringLiteral("Ctrl+Alt+O"), QKeySequence::PortableText));
                foundOpenFile = true;
            }
        }
        QVERIFY(foundOpenFile);
    }

    void destroyingAuxiliaryDialogsCancelsQueuedWork()
    {
        auto* filters = new PredefinedFiltersDialog;
        auto* highlighters = new HighlightersDialog;
        delete filters;
        delete highlighters;
        QCoreApplication::processEvents();
    }

    void filterDraftsApplyButCancelDoesNotSave()
    {
        auto& collection = PredefinedFiltersCollection::getSynced();
        const auto original = collection.getFilters();
        auto restore = qScopeGuard([&] { collection.saveToStorage(original); });
        collection.saveToStorage({{"original", "ERROR", false}});
        {
            PredefinedFiltersDialog dialog;
            dialog.filtersTableWidget->item(0, 1)->setText("cancelled");
            dialog.reject();
        }
        QCOMPARE(PredefinedFiltersCollection::getSynced().getFilters().at(0).pattern, QString("ERROR"));
        {
            PredefinedFiltersDialog dialog;
            dialog.filtersTableWidget->item(0, 1)->setText("applied");
            dialog.buttonBox->button(QDialogButtonBox::Apply)->click();
        }
        QCOMPARE(PredefinedFiltersCollection::getSynced().getFilters().at(0).pattern, QString("applied"));
    }
    void auxiliaryDialogsRetranslateWithoutLosingDrafts()
    {
        QCOMPARE(MainWindow::installLanguage("en"), 0);
        PredefinedFiltersDialog filters;
        HighlightersDialog highlighters;
        filters.filtersTableWidget->setRowCount(1);
        filters.filtersTableWidget->setItem(0, 0, new QTableWidgetItem("draft name"));
        filters.filtersTableWidget->setItem(0, 1, new QTableWidgetItem("draft pattern"));
        const auto filterTitle = filters.windowTitle();
        const auto highlighterTitle = highlighters.windowTitle();
        auto* editor = highlighters.findChild<HighlighterEdit*>();
        QVERIFY(editor);
        editor->setHighlighter(Highlighter{"draft", false, false, QColor("#123456"), QColor("#abcdef")});
        const auto regexpLabel = editor->patternTypeComboBox->itemText(0);
        QSignalSpy changes(editor, &HighlighterEdit::changed);
        QCOMPARE(MainWindow::installLanguage("zh_CN"), 0);
        QTRY_VERIFY(filters.windowTitle() != filterTitle);
        QTRY_VERIFY(highlighters.windowTitle() != highlighterTitle);
        QTRY_VERIFY(editor->patternTypeComboBox->itemText(0) != regexpLabel);
        QCOMPARE(filters.filtersTableWidget->item(0, 1)->text(), QString("draft pattern"));
        QCOMPARE(editor->highlighter().pattern(), QString("draft"));
        QCOMPARE(editor->highlighter().foreColor(), QColor("#123456"));
        QCOMPARE(changes.count(), 0);
        filters.reject();
        highlighters.reject();
        QCOMPARE(MainWindow::installLanguage("en"), 0);
    }

    void auxiliaryIconsFollowPalette()
    {
        PredefinedFiltersDialog filters;
        HighlightersDialog highlighters;
        auto* setEditor = highlighters.findChild<HighlighterSetEdit*>();
        QVERIFY(setEditor);
        QPalette light;
        light.setColor(QPalette::Window, Qt::white);
        filters.setPalette(light);
        highlighters.setPalette(light);
        QCoreApplication::processEvents();
        const auto before = filters.addFilterButton->icon().pixmap(16, 16).toImage();
        const auto beforeSet = setEditor->addHighlighterButton->icon().pixmap(16, 16).toImage();
        QVERIFY(!before.isNull());
        QPalette dark;
        dark.setColor(QPalette::Window, Qt::black);
        filters.setPalette(dark);
        highlighters.setPalette(dark);
        QTRY_VERIFY(filters.addFilterButton->icon().pixmap(16, 16).toImage() != before);
        QTRY_VERIFY(setEditor->addHighlighterButton->icon().pixmap(16, 16).toImage() != beforeSet);
    }
    void optionsOwnValidatorAndPreserveApplyCancel()
    {
        QCOMPARE(MainWindow::installLanguage("en"), 0);
        const bool wrap = Configuration::get().useTextWrap();
        const bool logical = Configuration::get().isSearchLogicalCombiningDefault();
        QPointer<const QValidator> validator;
        {
            OptionsDialog dialog;
            validator = dialog.pollIntervalLineEdit->validator();
            QVERIFY(validator);
            dialog.wrapTextCheckBox->setChecked(!wrap);
            dialog.logicalCombiningCheckBox->setChecked(!logical);
            QCOMPARE(MainWindow::installLanguage("zh_CN"), 0);
            QCoreApplication::processEvents();
            QCOMPARE(dialog.wrapTextCheckBox->isChecked(), !wrap);
            QCOMPARE(dialog.logicalCombiningCheckBox->isChecked(), !logical);
            QCOMPARE(dialog.caseSensitiveCheckBox->text(), QStringLiteral("区分大小写"));
            QCOMPARE(dialog.logicalCombiningCheckBox->text(), QStringLiteral("逻辑组合"));
            QCOMPARE(dialog.autoRefreshCheckBox->text(), QStringLiteral("自动刷新"));
            QCOMPARE(MainWindow::installLanguage("zh_TW"), 0);
            QCoreApplication::processEvents();
            QCOMPARE(dialog.caseSensitiveCheckBox->text(), QStringLiteral("區分大小寫"));
            QCOMPARE(dialog.logicalCombiningCheckBox->text(), QStringLiteral("邏輯組合"));
            QCOMPARE(dialog.autoRefreshCheckBox->text(), QStringLiteral("自動重新整理"));
            QCOMPARE(MainWindow::installLanguage("en"), 0);
            dialog.reject();
        }
        QVERIFY(validator.isNull());
        QCOMPARE(Configuration::get().useTextWrap(), wrap);
        QCOMPARE(Configuration::get().isSearchLogicalCombiningDefault(), logical);
        {
            OptionsDialog dialog;
            QCOMPARE(dialog.wrapTextCheckBox->isChecked(), wrap);
            dialog.wrapTextCheckBox->setChecked(!wrap);
            dialog.logicalCombiningCheckBox->setChecked(!logical);
            dialog.buttonBox->button(QDialogButtonBox::Apply)->click();
        }
        Configuration::getSynced();
        {
            OptionsDialog dialog;
            QCOMPARE(dialog.wrapTextCheckBox->isChecked(), !wrap);
            QCOMPARE(dialog.logicalCombiningCheckBox->isChecked(), !logical);
            dialog.wrapTextCheckBox->setChecked(wrap);
            dialog.logicalCombiningCheckBox->setChecked(logical);
            dialog.buttonBox->button(QDialogButtonBox::Apply)->click();
        }
    }
    void choosesSupportedPreBootstrapLanguage_data();
    void choosesSupportedPreBootstrapLanguage();
    void translatesBootstrapUi_data();
    void translatesBootstrapUi();
    void installsEnglishWithoutBundledQtTranslator();
    void rejectsMissingApplicationTranslator();
    void failedLanguageSelectionRollsBackOptionsDialog();
    void retranslatesShortcutNamesAfterEnglishPrewarm();
    void retranslatesExistingOptionsDialog();
    void showsUnknownConfiguredShortcutAction();
    void changingLanguageDoesNotWriteProgramDirectory();
    void retranslatesInvalidStorageValidationWithoutWriting();
    void changingOnlyLanguageDoesNotRequestRestart();
    void retranslatesOpenDocumentSearchAndQuickFindControls();
    void retranslatesCrawlerSemanticSearchStatus();
    void translatesExpressionErrors();
    void translatesStorageAndDownloadFailures();
    void resendsPerDocumentLoadingStateAfterTabSwitchAndLanguageChange();
    void opensEncodingMenuFromMenuBar();
    void rendersLayoutsAcrossThemesAndLanguages();
    void rendersAuxiliaryLayoutsAcrossThemesAndLanguages();
    void syntaxDialogTranslatesAndRenders();
    void searchStatusFollowsActiveDocument();
    void closesLastDocumentAndReopensThroughWorkspace();
    void activatesExistingDocumentInItsOwningWindow();
    void opensAndSearchesLargeLog();
    void searchesThroughExtractedPanel_data();
    void searchesThroughExtractedPanel();
    void acceptsThemeEventsBeforeDataBinding()
    {
        CrawlerWidget crawler;
        for (auto type : {QEvent::StyleChange, QEvent::PaletteChange,
                          QEvent::ApplicationPaletteChange, QEvent::LanguageChange}) {
            QEvent event(type);
            QCoreApplication::sendEvent(&crawler, &event);
        }
        QCoreApplication::processEvents();
        QVERIFY(!crawler.findChild<SearchPanel*>());
    }
    void destroyingWindowCancelsPendingVisualRefresh();
    void retranslatesExistingMainWindowChromeWithoutChangingDocumentState();
};

void ApplicationTranslationTest::choosesSupportedPreBootstrapLanguage_data()
{
    QTest::addColumn<QLocale>( "locale" );
    QTest::addColumn<QString>( "expectedLanguage" );

    QTest::newRow( "english" ) << QLocale{ QStringLiteral( "en_US" ) }
                                << QStringLiteral( "en" );
    QTest::newRow( "simplified-chinese" ) << QLocale{ QStringLiteral( "zh_CN" ) }
                                           << QStringLiteral( "zh_CN" );
    QTest::newRow( "traditional-chinese-taiwan" ) << QLocale{ QStringLiteral( "zh_TW" ) }
                                                   << QStringLiteral( "zh_TW" );
    QTest::newRow( "traditional-chinese-hong-kong" ) << QLocale{ QStringLiteral( "zh_HK" ) }
                                                      << QStringLiteral( "zh_TW" );
    QTest::newRow( "unsupported-falls-back-to-english" )
        << QLocale{ QStringLiteral( "de_DE" ) } << QStringLiteral( "en" );
}

void ApplicationTranslationTest::choosesSupportedPreBootstrapLanguage()
{
    QFETCH( QLocale, locale );
    QFETCH( QString, expectedLanguage );

    QCOMPARE( preBootstrapLanguage( locale ), expectedLanguage );
}

void ApplicationTranslationTest::translatesBootstrapUi_data()
{
    QTest::addColumn<QString>( "language" );
    QTest::addColumn<QString>( "title" );
    QTest::addColumn<QString>( "explanation" );
    QTest::addColumn<QString>( "userMode" );
    QTest::addColumn<QString>( "programMode" );
    QTest::addColumn<QString>( "customMode" );
    QTest::addColumn<QString>( "continueText" );
    QTest::addColumn<QString>( "bootstrapError" );

    QTest::newRow( "english" )
        << QStringLiteral( "en" ) << QStringLiteral( "Choose where ZzLogg stores its data" )
        << QStringLiteral( "Choose where ZzLogg stores its data." )
        << QStringLiteral( "User data directory" ) << QStringLiteral( "Program directory (data)" )
        << QStringLiteral( "Custom directory" ) << QStringLiteral( "Continue" )
        << QStringLiteral( "ZzLogg could not open its data directory:\nexample" );
    QTest::newRow( "simplified-chinese" )
        << QStringLiteral( "zh_CN" ) << QStringLiteral( "选择 ZzLogg 数据保存位置" )
        << QStringLiteral( "请选择 ZzLogg 数据的保存位置。" ) << QStringLiteral( "用户数据目录" )
        << QStringLiteral( "程序目录（data）" ) << QStringLiteral( "自定义目录" )
        << QStringLiteral( "继续" )
        << QStringLiteral( "ZzLogg 无法打开其数据目录：\nexample" );
    QTest::newRow( "traditional-chinese" )
        << QStringLiteral( "zh_TW" ) << QStringLiteral( "選擇 ZzLogg 資料儲存位置" )
        << QStringLiteral( "請選擇 ZzLogg 資料的儲存位置。" )
        << QStringLiteral( "使用者資料目錄" ) << QStringLiteral( "程式目錄（data）" )
        << QStringLiteral( "自訂目錄" ) << QStringLiteral( "繼續" )
        << QStringLiteral( "ZzLogg 無法開啟其資料目錄：\nexample" );
}

void ApplicationTranslationTest::translatesBootstrapUi()
{
    QFETCH( QString, language );
    QFETCH( QString, title );
    QFETCH( QString, explanation );
    QFETCH( QString, userMode );
    QFETCH( QString, programMode );
    QFETCH( QString, customMode );
    QFETCH( QString, continueText );
    QFETCH( QString, bootstrapError );

    QCOMPARE( MainWindow::installLanguage( language ), 0 );
    StorageBootstrapDialog dialog;
    auto* page = child<StorageLocationPage>( dialog, "storageLocationPage" );
    QCOMPARE( dialog.windowTitle(), title );
    QCOMPARE( child<QLabel>( *page, "storageLocationExplanation" )->text(), explanation );
    QCOMPARE( child<QRadioButton>( *page, "userStorageRadio" )->text(), userMode );
    QCOMPARE( child<QRadioButton>( *page, "programStorageRadio" )->text(), programMode );
    QCOMPARE( child<QRadioButton>( *page, "customStorageRadio" )->text(), customMode );
    QCOMPARE( child<QPushButton>( dialog, "storageContinueButton" )->text(), continueText );
    QCOMPARE( QApplication::translate(
                  "ApplicationRunner", "ZzLogg could not open its data directory:\n%1" )
                  .arg( QStringLiteral( "example" ) ),
              bootstrapError );
}

void ApplicationTranslationTest::installsEnglishWithoutBundledQtTranslator()
{
    QVERIFY( !QResource{ QStringLiteral( ":/i18n/qt_en.qm" ) }.isValid() );
    QResource appResource{ QStringLiteral( ":/i18n/en.qm" ) };
    QVERIFY( appResource.isValid() );
    QTranslator directTranslator;
    QVERIFY( directTranslator.load( QStringLiteral( ":/i18n/en.qm" ) ) );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    StorageBootstrapDialog dialog;
    QCOMPARE( dialog.windowTitle(), QStringLiteral( "Choose where ZzLogg stores its data" ) );
}

void ApplicationTranslationTest::rejectsMissingApplicationTranslator()
{
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    StorageBootstrapDialog dialog;
    const QString translatedTitle = dialog.windowTitle();
    QCOMPARE( translatedTitle, QStringLiteral( "Choose where ZzLogg stores its data" ) );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "missing" ) ), -1 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();

    QCOMPARE( dialog.windowTitle(), translatedTitle );
    QCOMPARE( QApplication::translate( "StorageBootstrapDialog", "选择 ZzLogg 数据保存位置" ),
              translatedTitle );
}

void ApplicationTranslationTest::failedLanguageSelectionRollsBackOptionsDialog()
{
    qApp->setProperty( "zzlogg.fluentUi", true );
    auto& config = Configuration::get();
    config.setLanguage( QStringLiteral( "en" ) );
    const bool configuredBold = config.useBoldFont();
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );

    OptionsDialog dialog;
    auto* const languageCombo = child<QComboBox>( dialog, "languageComboBox" );
    auto* const boldCheckBox = child<QCheckBox>( dialog, "boldFontCheckBox" );
    auto* const themeCombo = child<QComboBox>( dialog, "themeModeComboBox" );
    int englishIndex = languageCombo->findData( QStringLiteral( "en" ) );
    if ( englishIndex < 0 ) {
        languageCombo->addItem( QStringLiteral( "English" ), QStringLiteral( "en" ) );
        englishIndex = languageCombo->count() - 1;
    }
    languageCombo->setCurrentIndex( englishIndex );
    languageCombo->addItem( QStringLiteral( "Missing" ), QStringLiteral( "missing" ) );
    languageCombo->setCurrentIndex( languageCombo->count() - 1 );
    boldCheckBox->setChecked( !configuredBold );

    bool updateSucceeded = true;
    QVERIFY( QMetaObject::invokeMethod( &dialog, "updateConfigFromDialog", Qt::DirectConnection,
                                        Q_RETURN_ARG( bool, updateSucceeded ) ) );

    QVERIFY( !updateSucceeded );
    QCOMPARE( config.language(), QStringLiteral( "en" ) );
    QCOMPARE( config.useBoldFont(), configuredBold );
    QCOMPARE( languageCombo->currentData().toString(), QStringLiteral( "en" ) );
    QCOMPARE( themeCombo->itemText( themeCombo->findData( int( UiThemeMode::Light ) ) ),
              QStringLiteral( "Light" ) );
}

void ApplicationTranslationTest::retranslatesExistingOptionsDialog()
{
    qApp->setProperty( "zzlogg.fluentUi", true );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    OptionsDialog dialog;
    auto* theme = child<QComboBox>( dialog, "themeModeComboBox" );
    auto* accent = child<ZzFluentUI::ZzColorPickerButton>( dialog, "accentColorButton" );
    auto* colorTabs = child<QTabBar>( *accent, "zzColorPickerTabs" );
    QCOMPARE( colorTabs->tabToolTip( 0 ), QStringLiteral( "Spectrum" ) );
    accent->setSelectedColor( QColor( "#9c42bf" ) );
    auto* regexType = child<QComboBox>( dialog, "mainSearchBox" );
    auto* quickFindRegexType = child<QComboBox>( dialog, "quickFindSearchBox" );
    auto* regexpEngine = child<QComboBox>( dialog, "regexpEngineComboBox" );
    auto* encoding = child<QComboBox>( dialog, "encodingComboBox" );
    auto* storagePage = child<StorageLocationPage>( dialog, "storageLocationPage" );
    auto* shortcuts = child<QTableWidget>( dialog, "shortcutsTable" );
    const QVariant selectedThemeData = theme->currentData();
    const QVariant selectedRegexData = regexType->currentData();
    const QVariant selectedQuickFindRegexData = quickFindRegexType->currentData();
    const QVariant selectedEncodingData = encoding->currentData();

    QPointer<KeySequencePresenter> editedShortcut = qobject_cast<KeySequencePresenter*>(
        shortcuts->cellWidget( 0, 1 ) );
    QVERIFY( editedShortcut );
    const QString unsavedShortcut = editedShortcut->keySequence();

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();

    QCOMPARE( theme->itemText( theme->findData( int( UiThemeMode::Light ) ) ),
              QStringLiteral( "浅色" ) );
    QCOMPARE( theme->currentData(), selectedThemeData );
    QCOMPARE( child<QLabel>( dialog, "accentColorLabel" )->text(), QStringLiteral( "强调色" ) );
    QCOMPARE( accent->accessibleName(), QStringLiteral( "选择颜色" ) );
    QCOMPARE( colorTabs->tabToolTip( 0 ), QStringLiteral( "色谱" ) );
    QCOMPARE( accent->selectedColor(), QColor( "#9c42bf" ) );
    QCOMPARE( regexType->itemText( regexType->findData( int( SearchRegexpType::ExtendedRegexp ) ) ),
              QStringLiteral( "扩展正则表达式" ) );
    QCOMPARE( regexType->currentData(), selectedRegexData );
    QCOMPARE( quickFindRegexType->itemText(
                  quickFindRegexType->findData( int( SearchRegexpType::FixedString ) ) ),
              QStringLiteral( "固定字符串" ) );
    QCOMPARE( quickFindRegexType->currentData(), selectedQuickFindRegexData );
    QCOMPARE( regexpEngine->itemText( regexpEngine->findData( int( RegexpEngine::Hyperscan ) ) ),
              QStringLiteral( "Hyperscan" ) );
    QCOMPARE( encoding->itemText( encoding->findData( -1 ) ), QStringLiteral( "自动" ) );
    QCOMPARE( encoding->currentData(), selectedEncodingData );
    QVERIFY( editedShortcut );
    QCOMPARE( editedShortcut->keySequence(), unsavedShortcut );
    QCOMPARE( shortcuts->horizontalHeaderItem( 0 )->text(), QStringLiteral( "动作" ) );
    QCOMPARE( shortcuts->horizontalHeaderItem( 1 )->text(), QStringLiteral( "首选快捷键" ) );
    QCOMPARE( shortcuts->horizontalHeaderItem( 2 )->text(), QStringLiteral( "备选快捷键" ) );
    QCOMPARE( child<QLabel>( *storagePage, "storageLocationExplanation" )->text(),
              QStringLiteral( "请选择 ZzLogg 数据的保存位置。" ) );
    QCOMPARE( child<QRadioButton>( *storagePage, "userStorageRadio" )->text(),
              QStringLiteral( "用户数据目录" ) );
    QCOMPARE( child<QLabel>( *storagePage, "dataDirectoryLabel" )->text(),
              QStringLiteral( "数据目录：" ) );
    QCOMPARE( dialog.findChild<QTabWidget*>( QStringLiteral( "tabWidget" ) )
                  ->tabText( dialog.findChild<QTabWidget*>( QStringLiteral( "tabWidget" ) )
                                 ->indexOf( storagePage ) ),
              QStringLiteral( "存储" ) );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();

    QCOMPARE( theme->itemText( theme->findData( int( UiThemeMode::Light ) ) ),
              QStringLiteral( "淺色" ) );
    QCOMPARE( child<QLabel>( dialog, "accentColorLabel" )->text(), QStringLiteral( "強調色" ) );
    QCOMPARE( accent->accessibleName(), QStringLiteral( "選擇顏色" ) );
    QCOMPARE( colorTabs->tabToolTip( 0 ), QStringLiteral( "色譜" ) );
    QCOMPARE( accent->selectedColor(), QColor( "#9c42bf" ) );
    QCOMPARE( regexType->itemText( regexType->findData( int( SearchRegexpType::ExtendedRegexp ) ) ),
              QStringLiteral( "擴充正規表達式" ) );
    QCOMPARE( quickFindRegexType->itemText(
                  quickFindRegexType->findData( int( SearchRegexpType::FixedString ) ) ),
              QStringLiteral( "固定字串" ) );
    QCOMPARE( encoding->itemText( encoding->findData( -1 ) ), QStringLiteral( "自動" ) );
    QCOMPARE( shortcuts->horizontalHeaderItem( 0 )->text(), QStringLiteral( "動作" ) );
    QCOMPARE( child<QLabel>( *storagePage, "storageLocationExplanation" )->text(),
              QStringLiteral( "請選擇 ZzLogg 資料的儲存位置。" ) );
    QCOMPARE( child<QLabel>( *storagePage, "dataDirectoryLabel" )->text(),
              QStringLiteral( "資料目錄：" ) );
    QCOMPARE( dialog.findChild<QTabWidget*>( QStringLiteral( "tabWidget" ) )
                  ->tabText( dialog.findChild<QTabWidget*>( QStringLiteral( "tabWidget" ) )
                                 ->indexOf( storagePage ) ),
              QStringLiteral( "儲存" ) );
    QCOMPARE( theme->currentData(), selectedThemeData );
    QCOMPARE( regexType->currentData(), selectedRegexData );
    QCOMPARE( quickFindRegexType->currentData(), selectedQuickFindRegexData );
    QCOMPARE( encoding->currentData(), selectedEncodingData );
    QVERIFY( editedShortcut );
    QCOMPARE( editedShortcut->keySequence(), unsavedShortcut );
}

void ApplicationTranslationTest::retranslatesShortcutNamesAfterEnglishPrewarm()
{
    QCOMPARE( MainWindow::installLanguage( "en" ), 0 );
    const auto& definitions = ShortcutAction::defaultShortcutList();
    QVERIFY( definitions.find( ShortcutAction::MainWindowOpenFile ) != definitions.end() );
    QCOMPARE( ShortcutAction::displayName( ShortcutAction::MainWindowOpenFile ),
              QStringLiteral( "Open file" ) );

    OptionsDialog dialog;
    auto* shortcuts = child<QTableWidget>( dialog, "shortcutsTable" );
    const auto action = QString::fromLatin1( ShortcutAction::MainWindowOpenFile );
    int actionRow = -1;
    for ( int row = 0; row < shortcuts->rowCount(); ++row ) {
        if ( shortcuts->item( row, 0 )->data( Qt::UserRole ).toString() == action ) {
            actionRow = row;
            break;
        }
    }
    QVERIFY( actionRow >= 0 );

    auto* primaryShortcut
        = qobject_cast<KeySequencePresenter*>( shortcuts->cellWidget( actionRow, 1 ) );
    auto* secondaryShortcut
        = qobject_cast<KeySequencePresenter*>( shortcuts->cellWidget( actionRow, 2 ) );
    QVERIFY( primaryShortcut );
    QVERIFY( secondaryShortcut );
    const QString primaryKey = primaryShortcut->keySequence();
    const QString secondaryKey = secondaryShortcut->keySequence();

    QCOMPARE( MainWindow::installLanguage( "zh_CN" ), 0 );
    QCoreApplication::processEvents();
    QCOMPARE( ShortcutAction::displayName( ShortcutAction::MainWindowOpenFile ),
              QStringLiteral( "打开文件" ) );
    QCOMPARE( shortcuts->item( actionRow, 0 )->text(), QStringLiteral( "打开文件" ) );
    QCOMPARE( shortcuts->cellWidget( actionRow, 1 ), primaryShortcut );
    QCOMPARE( shortcuts->cellWidget( actionRow, 2 ), secondaryShortcut );
    QCOMPARE( primaryShortcut->keySequence(), primaryKey );
    QCOMPARE( secondaryShortcut->keySequence(), secondaryKey );

    QCOMPARE( MainWindow::installLanguage( "zh_TW" ), 0 );
    QCoreApplication::processEvents();
    QCOMPARE( ShortcutAction::displayName( ShortcutAction::MainWindowOpenFile ),
              QStringLiteral( "開啟檔案" ) );
    QCOMPARE( shortcuts->item( actionRow, 0 )->text(), QStringLiteral( "開啟檔案" ) );
    QCOMPARE( shortcuts->cellWidget( actionRow, 1 ), primaryShortcut );
    QCOMPARE( shortcuts->cellWidget( actionRow, 2 ), secondaryShortcut );
    QCOMPARE( primaryShortcut->keySequence(), primaryKey );
    QCOMPARE( secondaryShortcut->keySequence(), secondaryKey );
}

void ApplicationTranslationTest::showsUnknownConfiguredShortcutAction()
{
    auto& config = Configuration::get();
    const auto configuredShortcuts = config.shortcuts();
    const std::string unknownAction = "shortcut.unknown_action";
    config.setShortcuts( { { unknownAction, QStringList{ "Ctrl+Alt+U" } } } );

    OptionsDialog dialog;
    auto* shortcuts = child<QTableWidget>( dialog, "shortcutsTable" );
    int actionRow = -1;
    for ( int row = 0; row < shortcuts->rowCount(); ++row ) {
        if ( shortcuts->item( row, 0 )->data( Qt::UserRole ).toString()
             == QString::fromStdString( unknownAction ) ) {
            actionRow = row;
            break;
        }
    }
    QVERIFY( actionRow >= 0 );
    QCOMPARE( shortcuts->item( actionRow, 0 )->text(),
              QString::fromStdString( unknownAction ) );

    config.setShortcuts( configuredShortcuts );
}

void ApplicationTranslationTest::changingLanguageDoesNotWriteProgramDirectory()
{
    QTemporaryDir temporaryDirectory;
    QVERIFY( temporaryDirectory.isValid() );
    const QString applicationDirectory = temporaryDirectory.filePath( QStringLiteral( "program" ) );
    const QString userDataDirectory = temporaryDirectory.filePath( QStringLiteral( "user-data" ) );
    QVERIFY( QDir{}.mkpath( QDir{ applicationDirectory }.filePath( QStringLiteral( "data" ) ) ) );
    QVERIFY( QDir{}.mkpath( userDataDirectory ) );

    qApp->setProperty( "zzlogg.test.applicationDirectory", applicationDirectory );
    qApp->setProperty( "zzlogg.test.appConfigDirectory",
                       temporaryDirectory.filePath( QStringLiteral( "config" ) ) );
    qApp->setProperty( "zzlogg.test.userDataDirectory", userDataDirectory );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );

    {
        OptionsDialog dialog;
        auto* storagePage = child<StorageLocationPage>( dialog, "storageLocationPage" );
        storagePage->setLocation( { StorageMode::ProgramDirectory, {}, {}, false } );
        QVERIFY2( storagePage->isSelectionValid(), qPrintable( storagePage->validationError() ) );
        const StorageLocation selectedLocation = storagePage->location();
        const bool selectionValid = storagePage->isSelectionValid();

        const auto directory = QFileInfo{ applicationDirectory }.filesystemFilePath();
        // Probe files are created and removed during validation. An old mtime
        // detects those writes without depending on delayed filesystem events.
        std::error_code error;
        std::filesystem::last_write_time( directory,
            std::filesystem::file_time_type::clock::now() - std::chrono::hours{ 24 }, error );
        QVERIFY2( !error, error.message().c_str() );
        const auto before = std::filesystem::last_write_time( directory );

        QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        QTest::qWait( 200 );

        QVERIFY( std::filesystem::last_write_time( directory ) == before );
        QCOMPARE( storagePage->location().mode, selectedLocation.mode );
        QCOMPARE( storagePage->location().dataRoot, selectedLocation.dataRoot );
        QCOMPARE( storagePage->isSelectionValid(), selectionValid );

        // Positive control: a real validation must change this same baseline.
        storagePage->setLocation( selectedLocation );
        QVERIFY( std::filesystem::last_write_time( directory ) != before );
    }

    qApp->setProperty( "zzlogg.test.applicationDirectory", {} );
    qApp->setProperty( "zzlogg.test.appConfigDirectory", {} );
    qApp->setProperty( "zzlogg.test.userDataDirectory", {} );
}

void ApplicationTranslationTest::retranslatesInvalidStorageValidationWithoutWriting()
{
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    QTemporaryDir temporaryDirectory;
    QVERIFY( temporaryDirectory.isValid() );
    const QString invalidRoot
        = temporaryDirectory.filePath( QStringLiteral( "non-empty-storage-directory" ) );
    QVERIFY( QDir{}.mkpath( invalidRoot ) );
    const QString sentinelPath = QDir{ invalidRoot }.filePath( QStringLiteral( "user-data" ) );
    QFile file{ sentinelPath };
    QVERIFY( file.open( QIODevice::WriteOnly ) );
    QVERIFY( file.write( "user data" ) > 0 );
    file.close();

    StorageLocationPage page;
    page.setLocation( { StorageMode::CustomDirectory, invalidRoot, {}, false } );
    const StorageLocation selectedLocation = page.location();
    const QString normalizedRoot = QDir::cleanPath( invalidRoot );
    QVERIFY( !page.isSelectionValid() );
    QCOMPARE( page.validationError(),
              QStringLiteral( "storage directory is not an empty managed directory: %1" )
                  .arg( normalizedRoot ) );
    const auto directory = QFileInfo{ invalidRoot }.filesystemFilePath();
    // Ignore notifications still queued by setLocation's write probes on macOS.
    // Backdate the directory so even coarse timestamp resolution detects a
    // new create/delete cycle while the language change is processed.
    std::error_code error;
    std::filesystem::last_write_time( directory,
        std::filesystem::file_time_type::clock::now() - std::chrono::hours{ 24 }, error );
    QVERIFY2( !error, error.message().c_str() );
    const auto before = std::filesystem::last_write_time( directory );

    QSignalSpy validityChanged{ &page, &StorageLocationPage::validityChanged };

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QTest::qWait( 200 );

    QCOMPARE( page.validationError(),
              QStringLiteral( "存储目录不是空的受管目录：%1" ).arg( normalizedRoot ) );
    QCOMPARE( child<QLabel>( page, "storageValidationLabel" )->text(), page.validationError() );
    QCOMPARE( page.location().mode, selectedLocation.mode );
    QCOMPARE( page.location().dataRoot, selectedLocation.dataRoot );
    QVERIFY( !page.isSelectionValid() );
    QCOMPARE( validityChanged.count(), 0 );
    QVERIFY( std::filesystem::last_write_time( directory ) == before );
    QFile unchangedFile{ sentinelPath };
    QVERIFY( unchangedFile.open( QIODevice::ReadOnly ) );
    QCOMPARE( unchangedFile.readAll(), QByteArray( "user data" ) );

    page.setLocation( selectedLocation );
    QVERIFY( std::filesystem::last_write_time( directory ) != before );
}

void ApplicationTranslationTest::changingOnlyLanguageDoesNotRequestRestart()
{
    qApp->setProperty( "zzlogg.fluentUi", true );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    auto& config = Configuration::get();
    config.setLanguage( QStringLiteral( "en" ) );
    OptionsDialog dialog;
    auto* languageCombo = child<QComboBox>( dialog, "languageComboBox" );
    QSignalSpy restartSpy( &dialog, &OptionsDialog::restartRequested );
    bool restartWarningSeen = false;
    QTimer modalWatcher;
    connect( &modalWatcher, &QTimer::timeout, [&] {
        if ( auto* box = qobject_cast<QMessageBox*>( QApplication::activeModalWidget() ) ) {
            restartWarningSeen = true;
            box->accept();
        }
    } );
    modalWatcher.start( 10 );

    languageCombo->setCurrentIndex( languageCombo->findData( QStringLiteral( "zh_CN" ) ) );
    QVERIFY( QMetaObject::invokeMethod( &dialog, "updateConfigFromDialog", Qt::DirectConnection ) );
    QVERIFY( !restartWarningSeen );
    QCOMPARE( restartSpy.count(), 0 );
}

void ApplicationTranslationTest::retranslatesOpenDocumentSearchAndQuickFindControls()
{
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    QTemporaryDir logs;
    QVERIFY( logs.isValid() );
    const QString logPath = logs.filePath( QStringLiteral( "runtime-translation.log" ) );
    QFile log{ logPath };
    QVERIFY( log.open( QIODevice::WriteOnly | QIODevice::Text ) );
    QVERIFY( log.write( "matching line\nsecond matching line\n" ) > 0 );
    log.close();

    auto session = std::make_shared<Session>();
    MainWindow window{ WindowSession{ session, QStringLiteral( "runtime-translation" ), 0 }, UiThemeContext{testTheme()} };
    window.show();
    window.loadFileNonInteractive( logPath );
    auto* const documentTabs
        = window.findChild<TabbedCrawlerWidget*>( QStringLiteral( "documentTabs" ) );
    QVERIFY( documentTabs );
    QTRY_COMPARE_WITH_TIMEOUT( documentTabs->count(), 1, 5000 );
    auto* const crawler = qobject_cast<CrawlerWidget*>( documentTabs->widget( 0 ) );
    QVERIFY( crawler );
    QTRY_VERIFY_WITH_TIMEOUT( TranslationCrawlerAccess::loadingFinished( *crawler ), 5000 );
    QTRY_VERIFY_WITH_TIMEOUT( crawler->isVisible(), 5000 );
    QTRY_VERIFY_WITH_TIMEOUT( crawler->findChild<QComboBox*>( QStringLiteral( "mainSearchEdit" ) )
                                  != nullptr,
                              5000 );

    auto* const searchEdit = child<QComboBox>( *crawler, "mainSearchEdit" );
    auto* const searchButton = child<QToolButton>( *crawler, "mainSearchButton" );
    auto* const clearButton = child<QToolButton>( *crawler, "clearSearchButton" );
    auto* const matchCaseButton = child<QToolButton>( *crawler, "matchCaseButton" );
    auto* const autoRefreshButton = child<QToolButton>( *crawler, "searchRefreshButton" );
    auto* const keepResultsButton = child<QToolButton>( *crawler, "keepSearchResultsButton" );
    auto* const predefinedFilters
        = child<PredefinedFiltersComboBox>( *crawler, "predefinedFilters" );
    auto* const filteredResultsTabs = child<QTabWidget>( *crawler, "filteredResultsTabs" );
    auto* const clearHistory = child<QAction>( *crawler, "clearSearchHistoryAction" );
    auto* const editHistory = child<QAction>( *crawler, "editSearchHistoryAction" );
    auto* const saveFilter = child<QAction>( *crawler, "saveAsPredefinedFilterAction" );
    auto* const searchInfo = window.findChild<QLabel*>("searchStatusLabel");
    auto* const quickFind = child<QuickFindWidget>( window, "quickFindWidget" );

    QVERIFY( searchEdit );
    QVERIFY( searchButton );
    QVERIFY( clearButton );
    QVERIFY( matchCaseButton );
    QVERIFY( autoRefreshButton );
    QVERIFY( keepResultsButton );
    QVERIFY( predefinedFilters );
    QVERIFY( filteredResultsTabs );
    QVERIFY( clearHistory );
    QVERIFY( editHistory );
    QVERIFY( saveFilter );
    QVERIFY( searchInfo );
    QVERIFY( quickFind );

    auto* const ignoreCase = child<QCheckBox>( *quickFind, "ignoreCaseCheckBox" );
    auto* const previous = child<QToolButton>( *quickFind, "previousButton" );
    auto* const next = child<QToolButton>( *quickFind, "nextButton" );
    auto* const quickFindEdit = child<QLineEdit>( *quickFind, "quickFindEdit" );
    auto* const notification = child<QLabel>( *quickFind, "quickFindNotification" );

    QVERIFY( ignoreCase );
    QVERIFY( previous );
    QVERIFY( next );
    QVERIFY( quickFindEdit );
    QVERIFY( notification );

    searchEdit->setCurrentText( QStringLiteral( "matching" ) );
    searchButton->click();
    QTRY_COMPARE_WITH_TIMEOUT( searchInfo->text(), QStringLiteral( "2 matches found" ), 5000 );
    QCOMPARE( filteredResultsTabs->tabText( filteredResultsTabs->currentIndex() ),
              QStringLiteral( "Find \"matching\"" ) );
    const QWidget* const existingResults = filteredResultsTabs->currentWidget();
    QSignalSpy predefinedFilterChanged{ predefinedFilters,
                                        &PredefinedFiltersComboBox::filterChanged };
    QSignalSpy predefinedModelChanged{ predefinedFilters->model(),
                                       &QAbstractItemModel::dataChanged };
    const QString searchText = searchEdit->currentText();
    const bool matchCaseChecked = matchCaseButton->isChecked();
    const bool autoRefreshChecked = autoRefreshButton->isChecked();
    const bool keepResultsChecked = keepResultsButton->isChecked();

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();

    QCOMPARE( searchButton->text(), QStringLiteral( "搜索" ) );
    QCOMPARE( clearButton->text(), QStringLiteral( "清除搜索文本" ) );
    QCOMPARE( keepResultsButton->text(), QStringLiteral( "保留结果" ) );
    QCOMPARE( keepResultsButton->toolTip(),
              QStringLiteral( "保留这些结果，并在新窗口中显示后续结果" ) );
    QCOMPARE( matchCaseButton->toolTip(), QStringLiteral( "匹配大小写" ) );
    QCOMPARE( predefinedFilters->itemText( 0 ), QStringLiteral( "预定义过滤器" ) );
    QCOMPARE( predefinedFilterChanged.count(), 0 );
    QVERIFY( predefinedModelChanged.count() > 0 );
    QCOMPARE( filteredResultsTabs->currentWidget(), existingResults );
    QCOMPARE( filteredResultsTabs->tabText( filteredResultsTabs->currentIndex() ),
              QStringLiteral( "查找“matching”" ) );
    QCOMPARE( ignoreCase->text(), QStringLiteral( "忽略大小写(&C)" ) );
    QCOMPARE( previous->text(), QStringLiteral( "上一个" ) );
    QCOMPARE( next->text(), QStringLiteral( "下一个" ) );
    QCOMPARE( clearHistory->text(), QStringLiteral( "清除搜索历史" ) );
    QCOMPARE( editHistory->text(), QStringLiteral( "编辑搜索历史" ) );
    QCOMPARE( saveFilter->text(), QStringLiteral( "保存为过滤器" ) );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();

    QCOMPARE( child<QToolButton>( *crawler, "mainSearchButton" ), searchButton );
    QCOMPARE( child<QToolButton>( *crawler, "clearSearchButton" ), clearButton );
    QCOMPARE( child<QToolButton>( *crawler, "matchCaseButton" ), matchCaseButton );
    QCOMPARE( child<QToolButton>( *crawler, "keepSearchResultsButton" ), keepResultsButton );
    QCOMPARE( child<PredefinedFiltersComboBox>( *crawler, "predefinedFilters" ), predefinedFilters );
    QCOMPARE( child<QTabWidget>( *crawler, "filteredResultsTabs" ), filteredResultsTabs );
    QCOMPARE( child<QAction>( *crawler, "clearSearchHistoryAction" ), clearHistory );
    QCOMPARE( child<QAction>( *crawler, "editSearchHistoryAction" ), editHistory );
    QCOMPARE( child<QAction>( *crawler, "saveAsPredefinedFilterAction" ), saveFilter );
    QCOMPARE( child<QuickFindWidget>( window, "quickFindWidget" ), quickFind );
    QCOMPARE( child<QCheckBox>( *quickFind, "ignoreCaseCheckBox" ), ignoreCase );
    QCOMPARE( child<QToolButton>( *quickFind, "previousButton" ), previous );
    QCOMPARE( child<QToolButton>( *quickFind, "nextButton" ), next );
    QCOMPARE( searchEdit->currentText(), searchText );
    QCOMPARE( searchInfo->text(), QStringLiteral( "找到 2 個符合項目" ) );
    QCOMPARE( matchCaseButton->isChecked(), matchCaseChecked );
    QCOMPARE( autoRefreshButton->isChecked(), autoRefreshChecked );
    QCOMPARE( keepResultsButton->text(), QStringLiteral( "保留結果" ) );
    QCOMPARE( keepResultsButton->toolTip(),
              QStringLiteral( "保留這些結果，並在新視窗中顯示後續結果" ) );
    QCOMPARE( keepResultsButton->isChecked(), keepResultsChecked );
    QCOMPARE( predefinedFilterChanged.count(), 0 );
    QCOMPARE( filteredResultsTabs->currentWidget(), existingResults );
    QCOMPARE( filteredResultsTabs->tabText( filteredResultsTabs->currentIndex() ),
              QStringLiteral( "尋找「matching」" ) );

    quickFind->userActivate();
    quickFindEdit->setFocus();
    QTest::keyClicks( quickFindEdit, QStringLiteral( "not present" ) );
    next->click();
    QTRY_COMPARE_WITH_TIMEOUT( notification->text(),
                               QStringLiteral( "已到達檔案末尾，未找到符合項目。" ), 5000 );
}

void ApplicationTranslationTest::translatesExpressionErrors()
{
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    RegularExpression unquoted{ RegularExpressionPattern{ "text", false, false, true, true } };
    RegularExpression unmatched{ RegularExpressionPattern{ "\"text", false, false, true, true } };
    RegularExpression subpattern{ RegularExpressionPattern{ "\"text\" and other", false, false, true, true } };
    RegularExpression operators{ RegularExpressionPattern{ "\"text\" and", false, false, true, true } };
    RegularExpression regex{ RegularExpressionPattern{ "[", false, false, false, false } };
    RegularExpression parentheses{ RegularExpressionPattern{ "(", false, false, false, false } };
    for (const auto* expression : { &unquoted, &unmatched, &subpattern, &operators, &regex }) {
        QVERIFY( !expression->isValid() );
        QVERIFY( !expression->errorString().isEmpty() );
    }
    const auto english = unquoted.errorString();
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCOMPARE( unquoted.errorString(), QStringLiteral( "请用英文双引号包住每个筛选条件，例如 \"text\"。" ) );
    QCOMPARE( unmatched.errorString(), QStringLiteral( "筛选条件的双引号未成对，请补全。" ) );
    QCOMPARE( subpattern.errorString(), QStringLiteral( "每个筛选条件都必须用英文双引号包住，请检查引号和逻辑运算符。" ) );
    QCOMPARE( operators.errorString(), QStringLiteral( "逻辑表达式无效，请检查运算符和括号。" ) );
    QCOMPARE( regex.errorString(), QStringLiteral( "字符类缺少终止 ]" ) );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCOMPARE( unquoted.errorString(), QStringLiteral( "請用英文雙引號包住每個篩選條件，例如 \"text\"。" ) );
    QCOMPARE( parentheses.errorString(), QStringLiteral( "缺少右括號" ) );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    QCOMPARE( unquoted.errorString(), english );
}

void ApplicationTranslationTest::translatesStorageAndDownloadFailures()
{
    QTemporaryDir directory;
    QVERIFY( directory.isValid() );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    Downloader downloader;
    QFile output{ directory.filePath( "download.log" ) };
    QVERIFY( output.open( QIODevice::WriteOnly ) );
    QSignalSpy finished{ &downloader, &Downloader::finished };
    downloader.download( QUrl::fromLocalFile( directory.filePath( "missing.log" ) ), &output );
    QTRY_COMPARE( finished.count(), 1 );
    QCOMPARE( finished.front().front().toBool(), false );
    QVERIFY( !QFile::exists( output.fileName() ) );
    QCOMPARE( downloader.lastError(), QStringLiteral( "The requested file was not found on the server." ) );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCOMPARE( downloader.lastError(), QStringLiteral( "服务器上找不到请求的文件。" ) );
    const auto invalidRoot = StorageValidator::validate( "relative-path", false );
    QVERIFY( !invalidRoot.valid );
    QCOMPARE( invalidRoot.error, QStringLiteral( "存储目录必须是非空的绝对路径" ) );
    const auto filePath = directory.filePath( "existing-file" );
    QFile file{ filePath };
    QVERIFY( file.open( QIODevice::WriteOnly ) );
    file.close();
    const auto notDirectory = StorageValidator::validate( filePath, false );
    QVERIFY( !notDirectory.valid );
    QCOMPARE( notDirectory.error, QStringLiteral( "存储路径不是目录：%1" ).arg( filePath ) );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCOMPARE( downloader.lastError(), QStringLiteral( "伺服器上找不到請求的檔案。" ) );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
}

void ApplicationTranslationTest::retranslatesCrawlerSemanticSearchStatus()
{
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    QTemporaryDir logs;
    QVERIFY( logs.isValid() );
    const QString logPath = logs.filePath( QStringLiteral( "semantic-search-status.log" ) );
    QFile log{ logPath };
    QVERIFY( log.open( QIODevice::WriteOnly | QIODevice::Text ) );
    QVERIFY( log.write( "matching line\nsecond matching line\n" ) > 0 );
    log.close();

    auto session = std::make_shared<Session>();
    MainWindow window{ WindowSession{ session, QStringLiteral( "semantic-search-status" ), 0 }, UiThemeContext{testTheme()} };
    window.show();
    window.loadFileNonInteractive( logPath );
    auto* const documentTabs
        = window.findChild<TabbedCrawlerWidget*>( QStringLiteral( "documentTabs" ) );
    QVERIFY( documentTabs );
    QTRY_COMPARE_WITH_TIMEOUT( documentTabs->count(), 1, 5000 );
    auto* const crawler = qobject_cast<CrawlerWidget*>( documentTabs->currentWidget() );
    QVERIFY( crawler );
    QTRY_VERIFY_WITH_TIMEOUT( TranslationCrawlerAccess::loadingFinished( *crawler ), 5000 );
    QTRY_VERIFY_WITH_TIMEOUT( crawler->isVisible(), 5000 );

    auto* const searchEdit = child<QComboBox>( *crawler, "mainSearchEdit" );
    auto* const searchButton = child<QToolButton>( *crawler, "mainSearchButton" );
    auto* const searchInfo = crawler->findChild<InfoLine*>();
    auto* const searchStatus = window.findChild<QLabel*>("searchStatusLabel");
    QVERIFY(searchStatus);
    auto* const filteredResultsTabs = child<QTabWidget>( *crawler, "filteredResultsTabs" );
    QVERIFY( searchInfo );

    auto* const regexpButton = child<QToolButton>( *crawler, "useRegexpButton" );
    QVERIFY( regexpButton );
    regexpButton->setChecked( true );
    searchEdit->setCurrentText( QStringLiteral( "[" ) );
    searchButton->click();
    QTRY_VERIFY_WITH_TIMEOUT(
        searchInfo->text().startsWith( QStringLiteral( "Error in expression: " ) ), 5000 );
    const QPalette errorPalette = searchInfo->palette();
    QSignalSpy loadingFinishedAfterLanguageChange{ crawler, &CrawlerWidget::loadingFinished };

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QTRY_COMPARE( searchInfo->text(),
                  QStringLiteral( "表达式错误：字符类缺少终止 ]" ) );
    QCOMPARE( searchInfo->palette(), errorPalette );
    QCOMPARE( loadingFinishedAfterLanguageChange.count(), 0 );

    auto* const booleanButton = child<QToolButton>( *crawler, "booleanButton" );
    booleanButton->setChecked( true );
    searchEdit->setCurrentText( QStringLiteral( "dd" ) );
    searchButton->click();
    QTRY_COMPARE( searchInfo->text(), QStringLiteral( "表达式错误：请用英文双引号包住每个筛选条件，例如 \"text\"。" ) );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QTRY_COMPARE( searchInfo->text(), QStringLiteral( "表達式錯誤：請用英文雙引號包住每個篩選條件，例如 \"text\"。" ) );
    QCOMPARE( searchEdit->currentText(), QStringLiteral( "dd" ) );
    QVERIFY( booleanButton->isChecked() );
    booleanButton->setChecked( false );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    regexpButton->setChecked( false );
    searchEdit->setCurrentText( QStringLiteral( "matching" ) );
    searchButton->click();
    QTRY_COMPARE_WITH_TIMEOUT( searchStatus->text(), QStringLiteral( "2 matches found" ), 5000 );
    const QWidget* const existingResults = filteredResultsTabs->currentWidget();
    LogFilteredData* const existingSearchObject
        = TranslationCrawlerAccess::searchObject( *crawler );
    const QVariant initialInterruptCount
        = existingSearchObject->property( "interruptRequestCount" );
    QVERIFY( initialInterruptCount.isValid() );
    QVERIFY( initialInterruptCount.toULongLong() > 0 );
    QSignalSpy searchProgressed{ existingSearchObject, &LogFilteredData::searchProgressed };
    TranslationCrawlerAccess::publishActiveSearchProgress( *crawler, 2_lcount, 37 );
    QTRY_COMPARE( searchStatus->text(),
                  QStringLiteral( "Searching 37% · 2 matches found" ) );
    const int activeSearchState = TranslationCrawlerAccess::searchState( *crawler );
    QToolButton* const stopButton = TranslationCrawlerAccess::stopButton( *crawler );
    QToolButton* const clearButton = TranslationCrawlerAccess::clearButton( *crawler );
    QVERIFY( stopButton->isVisible() );
    QVERIFY( stopButton->isEnabled() );
    QVERIFY( searchButton->isHidden() );
    QVERIFY( clearButton->isHidden() );
    QCOMPARE( searchProgressed.count(), 1 );
    searchProgressed.clear();

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QTRY_COMPARE( searchStatus->text(),
                  QStringLiteral( "正在搜尋 37% · 已找到 2 個符合項目" ) );
    QCOMPARE( filteredResultsTabs->currentWidget(), existingResults );
    QCOMPARE( searchEdit->currentText(), QStringLiteral( "matching" ) );
    QCOMPARE( TranslationCrawlerAccess::searchObject( *crawler ), existingSearchObject );
    QCOMPARE( existingSearchObject->property( "interruptRequestCount" ).toULongLong(),
              initialInterruptCount.toULongLong() );
    QCOMPARE( TranslationCrawlerAccess::searchState( *crawler ), activeSearchState );
    QCOMPARE( TranslationCrawlerAccess::stopButton( *crawler ), stopButton );
    QCOMPARE( TranslationCrawlerAccess::clearButton( *crawler ), clearButton );
    QVERIFY( stopButton->isVisible() );
    QVERIFY( stopButton->isEnabled() );
    QVERIFY( searchButton->isHidden() );
    QVERIFY( clearButton->isHidden() );
    QCOMPARE( searchProgressed.count(), 0 );
    QCOMPARE( loadingFinishedAfterLanguageChange.count(), 0 );
}

void ApplicationTranslationTest::resendsPerDocumentLoadingStateAfterTabSwitchAndLanguageChange()
{
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    QTemporaryDir logs;
    QVERIFY( logs.isValid() );
    const QString firstPath = logs.filePath( QStringLiteral( "first-loading.log" ) );
    const QString secondPath = logs.filePath( QStringLiteral( "second-loading.log" ) );
    for ( const QString& path : { firstPath, secondPath } ) {
        QFile log{ path };
        QVERIFY( log.open( QIODevice::WriteOnly | QIODevice::Text ) );
        QVERIFY( log.write( "first line\nsecond line\n" ) > 0 );
    }

    auto session = std::make_shared<Session>();
    MainWindow window{ WindowSession{ session, QStringLiteral( "per-document-loading" ), 0 }, UiThemeContext{testTheme()} };
    auto* cancelLoading = window.findChild<QAction*>( QStringLiteral( "cancelFileLoadingAction" ) );
    QVERIFY( cancelLoading );
    QVERIFY( !cancelLoading->isVisible() );
    QVERIFY( !cancelLoading->isEnabled() );
    QCOMPARE( cancelLoading->toolTip(), QStringLiteral( "Cancel file loading" ) );
    window.show();
    window.loadFileNonInteractive( firstPath );
    window.loadFileNonInteractive( secondPath );

    auto* const documentTabs
        = window.findChild<TabbedCrawlerWidget*>( QStringLiteral( "documentTabs" ) );
    auto* const mainInfoLine
        = window.findChild<InfoLine*>( QStringLiteral( "mainInfoLine" ) );
    QVERIFY( documentTabs );
    QVERIFY( mainInfoLine );
    QTRY_COMPARE_WITH_TIMEOUT( documentTabs->count(), 2, 5000 );
    auto* const firstCrawler = qobject_cast<CrawlerWidget*>( documentTabs->widget( 0 ) );
    auto* const secondCrawler = qobject_cast<CrawlerWidget*>( documentTabs->widget( 1 ) );
    QVERIFY( firstCrawler );
    QVERIFY( secondCrawler );
    QTRY_VERIFY_WITH_TIMEOUT( TranslationCrawlerAccess::loadingFinished( *firstCrawler ), 5000 );
    QTRY_VERIFY_WITH_TIMEOUT( TranslationCrawlerAccess::loadingFinished( *secondCrawler ), 5000 );
    QVERIFY( !cancelLoading->isVisible() );

    documentTabs->setCurrentIndex( 0 );
    QCoreApplication::processEvents();
    QSignalSpy firstProgress{ firstCrawler, &CrawlerWidget::loadingProgressed };
    TranslationCrawlerAccess::publishLoadingProgress( *firstCrawler, 23 );
    QCOMPARE( firstProgress.count(), 1 );
    QVERIFY( cancelLoading->isVisible() );
    QVERIFY( cancelLoading->isEnabled() );
    QTRY_COMPARE( mainInfoLine->text(),
                  QDir::toNativeSeparators( firstPath )
                      + QStringLiteral( " - Indexing lines... (23 %)" ) );

    documentTabs->setCurrentIndex( 1 );
    QCoreApplication::processEvents();
    QVERIFY( !cancelLoading->isVisible() );
    QSignalSpy secondProgress{ secondCrawler, &CrawlerWidget::loadingProgressed };
    TranslationCrawlerAccess::publishLoadingProgress( *secondCrawler, 0 );
    QCOMPARE( secondProgress.count(), 1 );
    QVERIFY( cancelLoading->isVisible() );
    QTRY_COMPARE_WITH_TIMEOUT( mainInfoLine->text(),
                               QDir::toNativeSeparators( secondPath )
                                   + QStringLiteral( " - Indexing lines... (0 %)" ),
                               1000 );

    documentTabs->setCurrentIndex( 0 );
    QTRY_COMPARE( mainInfoLine->text(),
                  QDir::toNativeSeparators( firstPath )
                      + QStringLiteral( " - Indexing lines... (23 %)" ) );

    documentTabs->setCurrentIndex( 1 );
    QTRY_COMPARE( mainInfoLine->text(),
                  QDir::toNativeSeparators( secondPath )
                      + QStringLiteral( " - Indexing lines... (0 %)" ) );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QCOMPARE( documentTabs->currentWidget(), secondCrawler );
    QTRY_COMPARE( mainInfoLine->text(),
                  QDir::toNativeSeparators( secondPath )
                      + QStringLiteral( " - 正在索引行... (0 %)" ) );
    QCOMPARE( cancelLoading->toolTip(), QStringLiteral( "取消文件加载" ) );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QCOMPARE( cancelLoading->toolTip(), QStringLiteral( "取消檔案載入" ) );

    // A final 100% progress signal is still cancellable until completion arrives.
    TranslationCrawlerAccess::publishLoadingProgress( *secondCrawler, 100 );
    documentTabs->setCurrentIndex( 0 );
    TranslationCrawlerAccess::publishLoadingFinished( *firstCrawler, LoadingStatus::Successful );
    QVERIFY( !cancelLoading->isVisible() );
    QVERIFY( !cancelLoading->isEnabled() );
    documentTabs->setCurrentIndex( 1 );
    QVERIFY( cancelLoading->isVisible() );
    TranslationCrawlerAccess::publishLoadingFinished( *secondCrawler, LoadingStatus::Interrupted );
    QCOMPARE( documentTabs->count(), 1 );
    QVERIFY( !cancelLoading->isVisible() );
    TranslationCrawlerAccess::publishLoadingProgress( *firstCrawler, 0 );
    QVERIFY( cancelLoading->isVisible() );
    Q_EMIT documentTabs->tabCloseRequested( 0 );
    QCOMPARE( documentTabs->count(), 0 );
    QVERIFY( !cancelLoading->isVisible() );
    QVERIFY( !cancelLoading->isEnabled() );
}

void ApplicationTranslationTest::retranslatesExistingMainWindowChromeWithoutChangingDocumentState()
{
    // This catches an implementation that only retranslates controls created after the
    // translator is installed, or rebuilds the encoding menu and loses its selection.
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    QTemporaryDir logs;
    QVERIFY( logs.isValid() );
    const QString logPath = logs.filePath( QStringLiteral( "main-window-translation.log" ) );
    QFile log{ logPath };
    QVERIFY( log.open( QIODevice::WriteOnly | QIODevice::Text ) );
    QVERIFY( log.write( "matching line\nsecond matching line\n" ) > 0 );
    log.close();

    auto session = std::make_shared<Session>();
    MainWindow window{ WindowSession{ session, QStringLiteral( "main-window-translation" ), 0 }, UiThemeContext{testTheme()} };
    window.show();
    window.loadFileNonInteractive( logPath );

    auto* const documentTabs
        = window.findChild<TabbedCrawlerWidget*>( QStringLiteral( "documentTabs" ) );
    QVERIFY( documentTabs );
    QTRY_COMPARE_WITH_TIMEOUT( documentTabs->count(), 1, 5000 );
    auto* const crawler = qobject_cast<CrawlerWidget*>( documentTabs->currentWidget() );
    QVERIFY( crawler );
    QTRY_VERIFY_WITH_TIMEOUT( TranslationCrawlerAccess::loadingFinished( *crawler ), 5000 );
    QTRY_VERIFY_WITH_TIMEOUT( crawler->isVisible(), 5000 );

    auto* const searchEdit = child<QComboBox>( *crawler, "mainSearchEdit" );
    auto* const searchButton = child<QToolButton>( *crawler, "mainSearchButton" );
    auto* const searchInfo = window.findChild<QLabel*>("searchStatusLabel");
    QVERIFY( searchInfo );
    searchEdit->setCurrentText( QStringLiteral( "matching" ) );
    searchButton->click();
    QTRY_COMPARE_WITH_TIMEOUT( searchInfo->text(), QStringLiteral( "2 matches found" ), 5000 );

    auto* const recentFilesMenu = window.findChild<QMenu*>( QStringLiteral( "recentFilesMenu" ) );
    auto* const encodingMenu = window.findChild<QMenu*>( QStringLiteral( "encodingMenu" ) );
    auto* const trayOpenAction = window.findChild<QAction*>( QStringLiteral( "trayOpenAction" ) );
    auto* const trayQuitAction = window.findChild<QAction*>( QStringLiteral( "trayQuitAction" ) );
    auto* const dateField = window.findChild<QLabel*>( QStringLiteral( "dateField" ) );

    QVERIFY( recentFilesMenu );
    QVERIFY( encodingMenu );
    QVERIFY( trayOpenAction );
    QVERIFY( trayQuitAction );
    QVERIFY( dateField );

    auto* const encodingAutoAction
        = encodingMenu->findChild<QAction*>( QStringLiteral( "encodingAutoAction" ) );
    auto* const encodingSystemAction
        = encodingMenu->findChild<QAction*>( QStringLiteral( "encodingSystemAction" ) );
    QVERIFY( encodingAutoAction );
    QVERIFY( encodingSystemAction );

    QCOMPARE( recentFilesMenu->title(), QStringLiteral( "Open Recent" ) );
    QCOMPARE( QString{ encodingMenu->title() }.remove( '&' ), QStringLiteral( "Encoding" ) );
    QCOMPARE( encodingAutoAction->text(), QStringLiteral( "Auto" ) );
    QCOMPARE( encodingAutoAction->statusTip(),
              QStringLiteral( "Automatically detect the file's encoding" ) );
    QVERIFY( encodingSystemAction->text().startsWith( QStringLiteral( "System (" ) ) );
    QCOMPARE( trayOpenAction->text(), QStringLiteral( "Open window" ) );
    QCOMPARE( trayQuitAction->text(), QStringLiteral( "Quit" ) );
    QVERIFY( dateField->text().startsWith( QStringLiteral( "modified on " ) ) );

    const int currentTab = documentTabs->currentIndex();
    const QWidget* const currentDocument = documentTabs->currentWidget();
    const QString currentSearchText = searchEdit->currentText();
    const QString currentTitle = window.windowTitle();
    const bool autoEncodingChecked = encodingAutoAction->isChecked();

    QLabel* encodingField = nullptr;
    QLabel* lineNumberField = nullptr;
    for ( auto* candidate : window.findChildren<QLabel*>() ) {
        if ( candidate->text().startsWith( QStringLiteral( "Detected as " ) ) ) {
            encodingField = candidate;
        }
    }
    QVERIFY( encodingField );
    const QString encodingName
        = encodingField->text().mid( QStringLiteral( "Detected as " ).size() );
    QVERIFY( QMetaObject::invokeMethod(
        &window, "lineNumberHandler", Qt::DirectConnection,
        Q_ARG( LineNumber, LineNumber( 0 ) ), Q_ARG( LinesCount, LinesCount( 1 ) ),
        Q_ARG( LineColumn, LineColumn( 3 ) ), Q_ARG( LineLength, LineLength( 4 ) ) ) );
    for ( auto* candidate : window.findChildren<QLabel*>() ) {
        if ( candidate->text() == QStringLiteral( "Ln:1/2 Col:3 Sel:4|1" ) ) {
            lineNumberField = candidate;
            break;
        }
    }
    QVERIFY( lineNumberField );

    InfoLine* mainInfoLine = nullptr;
    const QString nativeLogPath = QDir::toNativeSeparators( logPath );
    for ( auto* candidate : window.findChildren<InfoLine*>() ) {
        if ( candidate->text() == nativeLogPath ) {
            mainInfoLine = candidate;
            break;
        }
    }
    QVERIFY( mainInfoLine );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();

    QCOMPARE( recentFilesMenu->title(), QStringLiteral( "最近打开文件" ) );
    // The existing Chinese menu translation retains a mnemonic suffix ("(&E)").
    QVERIFY( encodingMenu->title().startsWith( QStringLiteral( "编码" ) ) );
    QCOMPARE( encodingAutoAction->text(), QStringLiteral( "自动" ) );
    QCOMPARE( encodingAutoAction->statusTip(), QStringLiteral( "自动检测文件的编码" ) );
    QVERIFY( encodingSystemAction->text().startsWith( QStringLiteral( "跟随系统（" ) ) );
    QCOMPARE( trayOpenAction->text(), QStringLiteral( "打开窗口" ) );
    QCOMPARE( trayQuitAction->text(), QStringLiteral( "退出" ) );
    QVERIFY( window.windowTitle().contains( QStringLiteral( "ZzLogg" ) ) );
    QVERIFY( dateField->text().startsWith( QStringLiteral( "修改于 " ) ) );
    QCOMPARE( documentTabs->currentIndex(), currentTab );
    QCOMPARE( documentTabs->currentWidget(), currentDocument );
    QCOMPARE( searchEdit->currentText(), currentSearchText );
    QCOMPARE( searchInfo->text(), QStringLiteral( "找到2个匹配" ) );
    QCOMPARE( encodingAutoAction->isChecked(), autoEncodingChecked );
    QTRY_COMPARE( encodingField->text(), QStringLiteral( "检测到编码: %1" ).arg( encodingName ) );
    QTRY_COMPARE( lineNumberField->text(), QStringLiteral( "行：1/2 列：3 选择：4|1" ) );

    QVERIFY( QMetaObject::invokeMethod(
        &window, "lineNumberHandler", Qt::DirectConnection,
        Q_ARG( LineNumber, LineNumber( 0 ) ), Q_ARG( LinesCount, LinesCount( 2 ) ),
        Q_ARG( LineColumn, LineColumn( 0 ) ), Q_ARG( LineLength, LineLength( 4 ) ) ) );
    QCOMPARE( lineNumberField->text(), QStringLiteral( "行：1/2 选择：4|2" ) );

    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_TW" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();

    QCOMPARE( child<QMenu>( window, "recentFilesMenu" ), recentFilesMenu );
    QCOMPARE( child<QMenu>( window, "encodingMenu" ), encodingMenu );
    QCOMPARE( child<QAction>( *encodingMenu, "encodingAutoAction" ), encodingAutoAction );
    QCOMPARE( child<QAction>( *encodingMenu, "encodingSystemAction" ), encodingSystemAction );
    QCOMPARE( child<QAction>( window, "trayOpenAction" ), trayOpenAction );
    QCOMPARE( child<QAction>( window, "trayQuitAction" ), trayQuitAction );
    QVERIFY( encodingMenu->title().startsWith( QStringLiteral( "編碼" ) ) );
    QCOMPARE( documentTabs->currentIndex(), currentTab );
    QCOMPARE( documentTabs->currentWidget(), currentDocument );
    QCOMPARE( searchEdit->currentText(), currentSearchText );
    QCOMPARE( searchInfo->text(), QStringLiteral( "找到 2 個符合項目" ) );
    QCOMPARE( encodingAutoAction->isChecked(), autoEncodingChecked );
    QCOMPARE( encodingAutoAction->statusTip(), QStringLiteral( "自動偵測檔案的編碼" ) );
    QTRY_COMPARE( encodingField->text(), QStringLiteral( "偵測為 %1" ).arg( encodingName ) );
    QTRY_COMPARE( lineNumberField->text(), QStringLiteral( "行數：1/2 選取：4|2" ) );
    QCOMPARE( mainInfoLine->text(), nativeLogPath );
    QVERIFY( window.windowTitle().contains( QFileInfo{ logPath }.fileName() ) );
    QCOMPARE( window.windowTitle(), currentTitle );

    QVERIFY( QMetaObject::invokeMethod( &window, "updateLoadingProgress", Qt::DirectConnection,
                                        Q_ARG( int, 37 ) ) );
    QCOMPARE( mainInfoLine->text(),
              nativeLogPath + QStringLiteral( " - 正在建立行數索引... (37 %)" ) );
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "zh_CN" ) ), 0 );
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QTRY_COMPARE( mainInfoLine->text(),
                  nativeLogPath + QStringLiteral( " - 正在索引行... (37 %)" ) );
    QCOMPARE( documentTabs->currentWidget(), currentDocument );
    QCOMPARE( searchEdit->currentText(), currentSearchText );
}

void ApplicationTranslationTest::destroyingWindowCancelsPendingVisualRefresh()
{
    // Closing a window must cancel its queued style/icon work, not leave it for the next window.
    auto session = std::make_shared<Session>();
    auto* window = new MainWindow(
        WindowSession{ session, QStringLiteral( "pending-visual-refresh" ), 0 } );
    QEvent styleChange{ QEvent::StyleChange };
    QCoreApplication::sendEvent( window, &styleChange );
    delete window;
    bool queueDrained = false;
    QMetaObject::invokeMethod( qApp, [ &queueDrained ] { queueDrained = true; },
                               Qt::QueuedConnection );
    QCoreApplication::sendPostedEvents( nullptr, QEvent::MetaCall );
    QVERIFY( queueDrained );
}

void ApplicationTranslationTest::opensEncodingMenuFromMenuBar()
{
    // This catches reparenting the encoding QMenu as a regular child widget, which exposes its
    // checked "Auto" action in the window and prevents the top-level menu from opening.
    QCOMPARE( MainWindow::installLanguage( QStringLiteral( "en" ) ), 0 );
    auto session = std::make_shared<Session>();
    MainWindow window{ WindowSession{ session, QStringLiteral( "encoding-menu-popup" ), 0 }, UiThemeContext{testTheme()} };
    window.resize( 1600, 900 );
    window.show();
    QTRY_VERIFY( window.isVisible() );

    auto* const encodingMenu = child<QMenu>( window, "encodingMenu" );
    auto* const encodingAutoAction
        = child<QAction>( *encodingMenu, "encodingAutoAction" );
    QMenuBar* const mainMenuBar = commandMenuBar(window);
    QCOMPARE(window.windowChrome()->usesNativeFallback(), expectsNativeChrome());
    // Exercise the widget popup even when Cocoa normally exports the menu to the OS.
    mainMenuBar->setNativeMenuBar(false);
    QAction* const encodingMenuAction = encodingMenu->menuAction();

    QVERIFY( mainMenuBar->actions().contains( encodingMenuAction ) );
    QVERIFY( !mainMenuBar->actions().contains( encodingAutoAction ) );
    QVERIFY( encodingMenu->actions().contains( encodingAutoAction ) );
    QVERIFY( !encodingMenu->isVisible() );

    const QRect encodingActionGeometry = mainMenuBar->actionGeometry( encodingMenuAction );
    QVERIFY( encodingActionGeometry.isValid() );
    QTest::mouseClick( mainMenuBar, Qt::LeftButton, Qt::NoModifier,
                       encodingActionGeometry.center() );

    QTRY_VERIFY( encodingMenu->isVisible() );
    QVERIFY( encodingMenu->isWindow() );
    QCOMPARE( encodingMenu->windowType(), Qt::Popup );
    encodingMenu->hide();
}

void ApplicationTranslationTest::closesLastDocumentAndReopensThroughWorkspace()
{
    QCOMPARE(MainWindow::installLanguage(QStringLiteral("en")), 0);
    QTemporaryDir logs;
    const QString path = logs.filePath("workspace.log");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("one line\n") > 0);
    file.close();
    auto session = std::make_shared<Session>();
    MainWindow window(WindowSession(session, "workspace-integration", 0), {testTheme()});
    window.show();
    auto* workspace = window.findChild<DocumentWorkspace*>("documentTabs");
    QVERIFY(workspace);
    window.loadFileNonInteractive(path);
    QTRY_COMPARE(workspace->count(), 1);
    QPointer<CrawlerWidget> document = workspace->currentDocument();
    QVERIFY(document);
    QTRY_VERIFY_WITH_TIMEOUT(TranslationCrawlerAccess::loadingFinished(*document), 5000);
    Q_EMIT workspace->tabCloseRequested(0);
    QCOMPARE(workspace->count(), 0);
    QVERIFY(!session->getViewIfOpen(path));
    QCOMPARE(window.windowTitle(), expectsNativeChrome() ? QStringLiteral("Untitled - ZzLogg")
                                                        : QStringLiteral("ZzLogg"));
    auto* edit = commandMenuBar(window)->actions().at(1)->menu();
    QVERIFY(edit);
    QVERIFY(!edit->isEnabled());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(document.isNull());
    window.loadFileNonInteractive(path);
    QTRY_COMPARE(workspace->count(), 1);
    QVERIFY(edit->isEnabled());
    QVERIFY(window.windowTitle().contains("workspace.log"));
}

void ApplicationTranslationTest::activatesExistingDocumentInItsOwningWindow()
{
    QTemporaryDir logs;
    const QString path = logs.filePath("shared.log");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("shared log\n") > 0);
    file.close();
    auto session = std::make_shared<Session>();
    MainWindow first(WindowSession(session, "workspace-owner", 0), {testTheme()});
    MainWindow second(WindowSession(session, "workspace-other", 1), {testTheme()});
    auto* owner = first.findChild<DocumentWorkspace*>("documentTabs");
    auto* other = second.findChild<DocumentWorkspace*>("documentTabs");
    QVERIFY(owner);
    QVERIFY(other);
    first.loadFileNonInteractive(path);
    QTRY_COMPARE(owner->count(), 1);
    auto* original = owner->currentDocument();
    const QString otherPath = logs.filePath("other.log");
    QFile otherFile(otherPath);
    QVERIFY(otherFile.open(QIODevice::WriteOnly));
    QVERIFY(otherFile.write("another document\n") > 0);
    otherFile.close();
    first.loadFileNonInteractive(otherPath);
    QTRY_COMPARE(owner->count(), 2);
    QVERIFY(owner->currentDocument() != original);
    second.loadFileNonInteractive(path);
    QCOMPARE(owner->count(), 2);
    QCOMPARE(other->count(), 0);
    QCOMPARE(owner->currentDocument(), original);
    QCOMPARE(session->getViewIfOpen(path), static_cast<ViewInterface*>(original));
}

void ApplicationTranslationTest::rendersLayoutsAcrossThemesAndLanguages()
{
    // Exercise the real widgets/style, not a mockup, and retain images for visual inspection.
    auto* previousStyle = QApplication::style();
    const auto previousPalette = QApplication::palette();
    const auto previousFluent = qApp->property("zzlogg.fluentUi");
    previousStyle->setParent(nullptr);
    auto restore = qScopeGuard([&] {
        QApplication::setStyle(previousStyle);
        QApplication::setPalette(previousPalette);
        qApp->setProperty("zzlogg.fluentUi", previousFluent);
    });
    auto& theme = testTheme();
    qApp->setProperty("zzlogg.fluentUi", true);
    QApplication::setStyle(new ZzFluentUI::ZzFluentStyle(&theme));
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    const auto path = logs.filePath("example.log");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("2026-09-07 INFO Application started\n2026-09-07 WARN Retry connection\n2026-09-07 ERROR Connection refused\n");
    file.close();
    const QString captureDir = QDir(QStringLiteral(ZZLOGG_UI_CAPTURE_DIR))
        .filePath(QGuiApplication::platformName());
    QVERIFY(QDir().mkpath(captureDir));
    for (auto mode : {ZzFluentUI::ZzThemeMode::Light, ZzFluentUI::ZzThemeMode::Dark}) {
        theme.setMode(mode);
        for (const QString& language : {QStringLiteral("en"), QStringLiteral("zh_CN")}) {
            QCOMPARE(MainWindow::installLanguage(language), 0);
            auto session = std::make_shared<Session>();
            MainWindow window(WindowSession(session, "layout-capture", 0), {theme});
            window.loadFileNonInteractive(path);
            window.show();
            auto* tabs = window.findChild<TabbedCrawlerWidget*>("documentTabs");
            QVERIFY(tabs);
            QTRY_COMPARE(tabs->count(), 1);
            auto* crawler = qobject_cast<CrawlerWidget*>(tabs->currentWidget());
            QVERIFY(crawler);
            QTRY_VERIFY_WITH_TIMEOUT(TranslationCrawlerAccess::loadingFinished(*crawler), 5000);
            auto* panel = crawler->findChild<SearchPanel*>("searchPanel");
            QVERIFY(panel);
            QVERIFY(!panel->searchButton()->icon().isNull());
            QVERIFY(!panel->matchCaseButton()->icon().isNull());
            for (int width : {1400, 800}) {
                window.resize(width, 780);
                QTest::qWait(50);
                auto* title = qobject_cast<ZzFluentUI::ZzFluentTitleBar*>(window.menuWidget());
                QCOMPARE(window.windowChrome()->usesNativeFallback(), expectsNativeChrome());
                QCOMPARE(title == nullptr, expectsNativeChrome());
                if (title) {
                    QVERIFY(title->isVisible());
                    QCOMPARE(title->title(), window.windowTitle());
                } else {
                    QCOMPARE(window.menuWidget(), commandMenuBar(window));
                    QVERIFY(window.windowTitle().contains(QStringLiteral("example.log")));
                }
                QVERIFY(window.centralWidget()->isVisible());
                const QString name = QString("%1-%2-%3.png")
                    .arg(mode == ZzFluentUI::ZzThemeMode::Dark ? "dark" : "light", language)
                    .arg(width);
                QVERIFY(window.grab().save(QDir(captureDir).filePath(name)));
                const auto inputRect = panel->searchLineEdit()->geometry();
                const auto regexRect = panel->useRegexpButton()->geometry();
                const auto regexIcon = panel->useRegexpButton()->icon().cacheKey();
                panel->useRegexpButton()->setChecked(true);
                panel->booleanButton()->setChecked(true);
                QCoreApplication::processEvents();
                QCOMPARE(panel->searchLineEdit()->geometry(), inputRect);
                QCOMPARE(panel->useRegexpButton()->geometry(), regexRect);
                QCOMPARE(panel->useRegexpButton()->icon().cacheKey(), regexIcon);
                QVERIFY(panel->grab().save(QDir(captureDir).filePath("search-on-" + name)));
                for (auto* button : {panel->useRegexpButton(), panel->booleanButton()}) {
                    QToolTip::hideText();
                    QHelpEvent hover(QEvent::ToolTip, button->rect().center(),
                                     button->mapToGlobal(button->rect().center()));
                    QApplication::sendEvent(button, &hover);
                    QTRY_VERIFY(QToolTip::isVisible());
                    QWidget* popup = nullptr;
                    for (auto* top : QApplication::topLevelWidgets()) {
                        if (top->isVisible() && top->windowType() == Qt::ToolTip) popup = top;
                    }
                    QVERIFY(popup);
                    QVERIFY(popup->grab().save(QDir(captureDir).filePath(button->objectName() + "-" + name)));
                }
                QToolTip::hideText();
                panel->useRegexpButton()->setChecked(false);
                panel->booleanButton()->setChecked(false);
                QCoreApplication::processEvents();
                QCOMPARE(panel->searchLineEdit()->geometry(), inputRect);
                QVERIFY(panel->grab().save(QDir(captureDir).filePath("search-off-" + name)));
            }
        }
    }
}

void ApplicationTranslationTest::searchStatusFollowsActiveDocument()
{
    auto* previousStyle = QApplication::style();
    const auto previousPalette = QApplication::palette();
    const auto previousFluent = qApp->property("zzlogg.fluentUi");
    previousStyle->setParent(nullptr);
    auto& theme = testTheme();
    const auto previousMode = theme.mode();
    auto restore = qScopeGuard([&] {
        theme.setMode(previousMode);
        QApplication::setStyle(previousStyle);
        QApplication::setPalette(previousPalette);
        qApp->setProperty("zzlogg.fluentUi", previousFluent);
        MainWindow::installLanguage("en");
    });
    theme.setMode(ZzFluentUI::ZzThemeMode::Light);
    qApp->setProperty("zzlogg.fluentUi", true);
    QApplication::setStyle(new ZzFluentUI::ZzFluentStyle(&theme));
    QCOMPARE(MainWindow::installLanguage("en"), 0);
    QTemporaryDir logs;
    for (const auto& name : {"first.log", "second.log"}) {
        QFile file(logs.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("ERROR first\nINFO second\nERROR third\n");
    }
    MainWindow window(WindowSession(std::make_shared<Session>(), "search-status", 0), {testTheme()});
    window.resize(1100, 720);
    window.show();
    window.loadFileNonInteractive(logs.filePath("first.log"));
    auto* tabs = window.findChild<DocumentWorkspace*>("documentTabs");
    QVERIFY(tabs);
    auto* first = tabs->currentDocument();
    QVERIFY(first);
    QTRY_VERIFY(TranslationCrawlerAccess::loadingFinished(*first));
    auto* panel = first->findChild<SearchPanel*>();
    QVERIFY(panel);
    auto* status = window.findChild<QLabel*>("searchStatusLabel");
    auto* progress = window.findChild<QProgressBar*>("searchStatusProgress");
    QVERIFY(status && progress);
    QVERIFY(window.statusBar()->isAncestorOf(status));
    QVERIFY(status->text().isEmpty());
    QVERIFY(progress->isHidden());
    panel->useRegexpButton()->setChecked(false);
    panel->booleanButton()->setChecked(false);
    panel->inverseButton()->setChecked(false);
    QCoreApplication::processEvents();
    const auto inputWidth = panel->searchLineEdit()->width();
    panel->searchLineEdit()->setEditText("ERROR");
    panel->searchButton()->click();
    QTRY_COMPARE(status->text(), QString("2 matches found"));
    QVERIFY(status->isVisible());
    QVERIFY(panel->searchInfoLine()->isHidden());
    QTRY_COMPARE(panel->searchLineEdit()->width(), inputWidth);
    QCOMPARE(status->toolTip(), status->text());
    QVERIFY(status->mapTo(window.statusBar(), QPoint{}).x() < 20);
    window.statusBar()->showMessage("Temporary menu help");
    window.statusBar()->clearMessage();
    QVERIFY(status->isVisible());
    QCOMPARE(status->text(), QString("2 matches found"));

    window.loadFileNonInteractive(logs.filePath("second.log"));
    auto* second = tabs->currentDocument();
    QVERIFY(second && second != first);
    QTRY_VERIFY(TranslationCrawlerAccess::loadingFinished(*second));
    QVERIFY(status->text().isEmpty());
    TranslationCrawlerAccess::publishActiveSearchProgress(*first, 1_lcount, 37);
    QCoreApplication::processEvents();
    QVERIFY(status->text().isEmpty());
    tabs->setCurrentWidget(first);
    QTRY_COMPARE(progress->value(), 37);
    QVERIFY(progress->isVisible());
    QVERIFY(panel->searchInfoLine()->isHidden());
    QVERIFY(status->text().contains("37%"));
    QCOMPARE(MainWindow::installLanguage("zh_CN"), 0);
    QTRY_VERIFY(status->text().contains(QString::fromUtf8("正在搜索")));
    QVERIFY(status->text().contains("37%"));
    const auto captureDir = QDir(QStringLiteral(ZZLOGG_UI_CAPTURE_DIR)).filePath(QGuiApplication::platformName());
    QVERIFY(QDir().mkpath(captureDir));
    QVERIFY(window.grab().save(captureDir + "/search-statusbar-progress.png"));
    // Native fonts/styles may impose a minimum width above 800 (e.g. on Windows).
    // A large count must not grow that settled width or displace metadata.
    window.resize(800, 600);
    QCoreApplication::processEvents();
    const auto narrowWidth = window.width();
    auto* searchArea = window.findChild<QWidget*>("searchStatusArea");
    QVERIFY(searchArea);
    const auto minimumSearchWidth = searchArea->minimumSizeHint().width();
    TranslationCrawlerAccess::publishActiveSearchProgress(*first, LinesCount{1234567890}, 45);
    QCoreApplication::processEvents();
    QTRY_VERIFY(status->text().contains("1234567890"));
    QCOMPARE(window.width(), narrowWidth);
    QCOMPARE(searchArea->minimumSizeHint().width(), minimumSearchWidth);
    auto* encoding = window.findChild<QLabel*>("encodingField");
    QVERIFY(encoding && encoding->isVisible());
    QVERIFY(window.rect().contains(encoding->mapTo(&window, encoding->rect().bottomRight())));
    QCOMPARE(status->toolTip(), status->text());
    window.resize(1100, 720);
    TranslationCrawlerAccess::publishActiveSearchProgress(*first, 2_lcount, 100);
    QTRY_VERIFY(progress->isHidden());
    QTRY_COMPARE(status->text(), QString::fromUtf8("找到2个匹配"));
    QTRY_VERIFY(status->mapTo(window.statusBar(), QPoint{}).x() < 20);
    QVERIFY(window.grab().save(captureDir + "/search-statusbar.png"));
    theme.setMode(ZzFluentUI::ZzThemeMode::Dark);
    QCoreApplication::processEvents();
    QVERIFY(window.grab().save(captureDir + "/search-statusbar-dark.png"));
    theme.setMode(ZzFluentUI::ZzThemeMode::Light);

    panel->useRegexpButton()->setChecked(true);
    panel->searchLineEdit()->setEditText("[");
    panel->searchButton()->click();
    QTRY_VERIFY(panel->searchInfoLine()->isVisible());
    QVERIFY(panel->searchInfoLine()->text().contains(QString::fromUtf8("表达式错误")));
    QVERIFY(status->text().isEmpty());
    QVERIFY(progress->isHidden());
    panel->useRegexpButton()->setChecked(false);
    panel->searchLineEdit()->setEditText("absent");
    panel->searchButton()->click();
    QTRY_COMPARE(status->text(), QString::fromUtf8("未找到匹配"));
    QVERIFY(panel->searchInfoLine()->isHidden());
    panel->clearButton()->click();
    // Clearing the input alone preserves the existing result, as before.
    panel->searchButton()->click();
    QTRY_VERIFY(status->text().isEmpty());
    QVERIFY(progress->isHidden());
    tabs->setCurrentWidget(second);
    auto* secondPanel = second->findChild<SearchPanel*>();
    QVERIFY(secondPanel);
    secondPanel->useRegexpButton()->setChecked(false);
    secondPanel->booleanButton()->setChecked(false);
    secondPanel->inverseButton()->setChecked(false);
    secondPanel->searchLineEdit()->setEditText("INFO");
    secondPanel->searchButton()->click();
    QTRY_COMPARE(status->text(), QString::fromUtf8("找到1个匹配"));
    tabs->setCurrentWidget(first);
    QVERIFY(status->text().isEmpty());
    TranslationCrawlerAccess::publishActiveSearchProgress(*first, 1_lcount, 37);
    QTRY_VERIFY(progress->isVisible());
    tabs->closeDocument(tabs->indexOf(first));
    QCOMPARE(tabs->currentDocument(), second);
    QTRY_COMPARE(status->text(), QString::fromUtf8("找到1个匹配"));
    QVERIFY(progress->isHidden());
    tabs->closeDocument(0);
    QVERIFY(status->text().isEmpty());
    QVERIFY(progress->isHidden());
    QCOMPARE(MainWindow::installLanguage("en"), 0);
}

void ApplicationTranslationTest::syntaxDialogTranslatesAndRenders()
{
    auto* previousStyle = QApplication::style();
    const auto previousPalette = QApplication::palette();
    const auto previousFluent = qApp->property("zzlogg.fluentUi");
    previousStyle->setParent(nullptr);
    auto& theme = testTheme();
    const auto previousMode = theme.mode();
    auto restore = qScopeGuard([&] {
        theme.setMode(previousMode);
        QApplication::setStyle(previousStyle);
        QApplication::setPalette(previousPalette);
        qApp->setProperty("zzlogg.fluentUi", previousFluent);
        MainWindow::installLanguage("en");
    });
    qApp->setProperty("zzlogg.fluentUi", true);
    QApplication::setStyle(new ZzFluentUI::ZzFluentStyle(&theme));
    QTemporaryDir logs;
    const auto path = logs.filePath("android.log");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("12-01 10:24:35.120  1520  1604 I Network: Connection established\n"
               "12-01 10:24:35.140  1520  1604 D Network: retry=0 address=192.168.1.20\n"
               "12-01 10:24:36.220  1520  1604 W Network: Request timed out (3000 ms)\n"
               "12-01 10:24:37.300  1520  1604 E AndroidRuntime: java.net.SocketTimeoutException\n"
               "12-01 10:24:37.301  1520  1604 E AndroidRuntime:     at example.Client.connect(Client.java:42)\n");
    file.close();
    const QString captureDir = QDir(QStringLiteral(ZZLOGG_UI_CAPTURE_DIR))
        .filePath(QGuiApplication::platformName());
    QVERIFY(QDir().mkpath(captureDir));
    for (const bool dark : {false, true}) {
        theme.setMode(dark ? ZzFluentUI::ZzThemeMode::Dark : ZzFluentUI::ZzThemeMode::Light);
        QCOMPARE(MainWindow::installLanguage("en"), 0);
        MainWindow window(WindowSession(std::make_shared<Session>(), "syntax-capture", 0), {theme});
        window.resize(1100, 720);
        window.loadFileNonInteractive(path);
        window.show();
        auto* document = window.findChild<CrawlerWidget*>();
        QVERIFY(document);
        QTRY_COMPARE(document->syntaxDefinitionName(), QString("Logcat"));
        auto* indicator = window.findChild<QToolButton*>("languageButton");
        QVERIFY(indicator);
        QTRY_COMPARE(indicator->text(), QString("Logcat"));
        auto* action = window.findChild<QAction*>("configureSyntaxHighlightingAction");
        QVERIFY(action);
        action->trigger();
        auto* dialog = window.findChild<SyntaxHighlightingDialog*>();
        QVERIFY(dialog);
        auto* search = dialog->findChild<QLineEdit*>("syntaxSearchEdit");
        auto* tree = dialog->findChild<QTreeWidget*>("syntaxLanguageTree");
        auto* preview = dialog->findChild<QPlainTextEdit*>("syntaxPreview");
        auto* lightTheme = dialog->findChild<QComboBox*>("syntaxLightThemeCombo");
        auto* darkTheme = dialog->findChild<QComboBox*>("syntaxDarkThemeCombo");
        QVERIFY(search && tree && preview && lightTheme && darkTheme);
        // Newly exposed definitions are searchable by extension, not just name.
        search->setText("*.qml");
        bool found = false;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if (!(*it)->isHidden() && (*it)->text(0) == QString("QML")) found = true;
        QVERIFY(found);
        search->setText("Logcat");
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == QString("syntax:Logcat"))
                tree->setCurrentItem(*it);
        QCOMPARE(dialog->selectedLanguage(), QString("syntax:Logcat"));
        if (dark) darkTheme->setCurrentIndex(darkTheme->findData("Dracula"));
        else lightTheme->setCurrentIndex(lightTheme->findData("Breeze Light"));
        QTRY_VERIFY(!preview->extraSelections().isEmpty());
        QCOMPARE(MainWindow::installLanguage("zh_TW"), 0);
        QTRY_COMPARE(dialog->windowTitle(), QString::fromUtf8("語法醒目提示"));
        QCOMPARE(MainWindow::installLanguage("zh_CN"), 0);
        QTRY_COMPARE(dialog->windowTitle(), QString::fromUtf8("语法高亮"));
        QVERIFY(search->placeholderText().contains(QString::fromUtf8("扩展名")));
        QCOMPARE(dialog->selectedLanguage(), QString("syntax:Logcat"));
        auto* apply = dialog->findChild<QPushButton*>("applySyntaxButton");
        QVERIFY(apply);
        QTRY_COMPARE(apply->text(), QString::fromUtf8("应用"));
        QTRY_VERIFY(!preview->extraSelections().isEmpty());
        QVERIFY(dialog->grab().save(captureDir + (dark ? "/syntax-dark.png" : "/syntax-light.png")));
        dialog->reject();
        QCoreApplication::processEvents();
        QVERIFY(window.grab().save(captureDir + (dark ? "/syntax-logcat-dark.png" : "/syntax-logcat-light.png")));
    }
}

void ApplicationTranslationTest::rendersAuxiliaryLayoutsAcrossThemesAndLanguages()
{
    const auto previousFluent = qApp->property( "zzlogg.fluentUi" );
    auto* previousStyle = QApplication::style();
    const auto previousPalette = QApplication::palette();
    previousStyle->setParent(nullptr);
    auto restore = qScopeGuard([&] {
        qApp->setProperty( "zzlogg.fluentUi", previousFluent );
        QApplication::setStyle(previousStyle);
        QApplication::setPalette(previousPalette);
        MainWindow::installLanguage("en");
    });
    auto& theme = testTheme();
    qApp->setProperty( "zzlogg.fluentUi", true );
    QApplication::setStyle(new ZzFluentUI::ZzFluentStyle(&theme));
    const QString captureDir = QDir(QStringLiteral(ZZLOGG_UI_CAPTURE_DIR))
        .filePath(QGuiApplication::platformName());
    QVERIFY(QDir().mkpath(captureDir));
    OptionsDialog options;
    HighlightersDialog highlighters;
    PredefinedFiltersDialog filters;
    const QList<QPair<QString, QWidget*>> windows {
        {"options", &options}, {"highlighters", &highlighters},
        {"filters", &filters}
    };
    for (auto mode : {ZzFluentUI::ZzThemeMode::Light, ZzFluentUI::ZzThemeMode::Dark}) {
        theme.setMode(mode);
        for (const QString& language : {QStringLiteral("en"), QStringLiteral("zh_CN")}) {
            QCOMPARE(MainWindow::installLanguage(language), 0);
            for (const auto& entry : windows) {
                auto* window = entry.second;
                window->resize(1000, 680);
                window->show();
                QTest::qWait(50);
                QVERIFY(window->isVisible());
                QVERIFY(window->palette().color(QPalette::Text)
                        != window->palette().color(QPalette::Base));
                const auto name = QString("aux-%1-%2-%3.png").arg(entry.first,
                    mode == ZzFluentUI::ZzThemeMode::Dark ? "dark" : "light", language);
                QVERIFY(window->grab().save(QDir(captureDir).filePath(name)));
                if ( window == &options ) {
                    auto* tabs = options.findChild<QTabWidget*>( "tabWidget" );
                    const int previousTab = tabs->currentIndex();
                    tabs->setCurrentWidget( options.findChild<QWidget*>( "viewTab" ) );
                    QCoreApplication::processEvents();
                    QVERIFY( options.grab().save( QDir( captureDir ).filePath( "view-" + name ) ) );
                    tabs->setCurrentIndex( previousTab );
                }
                window->hide();
            }
        }
    }
}

void ApplicationTranslationTest::searchesThroughExtractedPanel_data()
{
    QTest::addColumn<QString>("pattern");
    QTest::addColumn<bool>("regex");
    QTest::addColumn<bool>("boolean");
    QTest::addColumn<bool>("inverse");
    QTest::addColumn<int>("matches");
    QTest::addColumn<bool>("tailMatches");
    QTest::newRow("plain") << QString("ERROR") << false << false << false << 1 << false;
    QTest::newRow("regex") << QString("^(ERROR|WARN)") << true << false << false << 2 << false;
    QTest::newRow("boolean") << QString("\"ERROR\" or \"WARN\"") << true << true << false << 2 << false;
    QTest::newRow("inverse") << QString("ERROR") << false << false << true << 3 << false;
    QTest::newRow("matching-tail-recount") << QString("ERROR") << false << false << false << 1 << true;
}

void ApplicationTranslationTest::searchesThroughExtractedPanel()
{
    QFETCH(QString, pattern);
    QFETCH(bool, regex);
    QFETCH(bool, boolean);
    QFETCH(bool, inverse);
    QFETCH(int, matches);
    QFETCH(bool, tailMatches);
    QCOMPARE(MainWindow::installLanguage(QStringLiteral("en")), 0);
    // FSEvents reports canonical paths, including macOS /private/var.
    CanonicalTemporaryDir logs;
    QVERIFY(logs.isValid());
    QFile file(logs.filePath("search.log"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray data = tailMatches
        ? QByteArray("ERROR alpha\nINFO beta\nerror gamma\nWARN alpha\n")
        : QByteArray("ERROR alpha\nWARN alpha\nerror gamma\nINFO beta\n");
    QCOMPARE(file.write(data), qint64(data.size()));
    file.close();
    auto session = std::make_shared<Session>();
    MainWindow window(WindowSession(session, "panel-search", 0), UiThemeContext{testTheme()});
    window.show();
    window.loadFileNonInteractive(file.fileName());
    auto* tabs = window.findChild<TabbedCrawlerWidget*>("documentTabs");
    QVERIFY(tabs);
    QTRY_COMPARE(tabs->count(), 1);
    auto* crawler = qobject_cast<CrawlerWidget*>(tabs->currentWidget());
    QVERIFY(crawler);
    QTRY_VERIFY(TranslationCrawlerAccess::loadingFinished(*crawler));
    auto* panel = crawler->findChild<SearchPanel*>("searchPanel");
    QVERIFY(panel);
    QCOMPARE(crawler->orientation(), Qt::Vertical);
    QCOMPARE(crawler->count(), 2);
    panel->searchRefreshButton()->setChecked(false);
    panel->matchCaseButton()->setChecked(true);
    panel->useRegexpButton()->setChecked(regex);
    panel->booleanButton()->setChecked(boolean);
    panel->inverseButton()->setChecked(inverse);
    panel->searchLineEdit()->setEditText(pattern);
    QSignalSpy requests(panel, &SearchPanel::searchRequested);
    QTest::keyClick(panel->searchLineEdit(), Qt::Key_Return);
    QCOMPARE(requests.count(), 1);
    QTRY_COMPARE(window.findChild<QLabel*>("searchStatusLabel")->text(),
                 matches == 1 ? QString("1 match found") : QString("%1 matches found").arg(matches));
    auto* results = crawler->resultsTabs();
    QCOMPARE(results->count(), 1);
    QPointer<QWidget> original = results->currentWidget();
    panel->keepSearchResultsButton()->setChecked(true);
    panel->booleanButton()->setChecked(false);
    panel->inverseButton()->setChecked(false);
    panel->useRegexpButton()->setChecked(false);
    panel->searchLineEdit()->setEditText("alpha");
    panel->searchButton()->click();
    QCOMPARE(requests.count(), 2);
    QTRY_COMPARE(window.findChild<QLabel*>("searchStatusLabel")->text(), QString("2 matches found"));
    QCOMPARE(results->count(), 2);
    results->setCurrentIndex(0);
    QCOMPARE(results->currentWidget(), original.data());
    results->setCurrentIndex(1);
    Q_EMIT results->tabCloseRequested(0);
    QTRY_VERIFY(original.isNull());
    QTRY_COMPARE(results->count(), 1);
    panel->clearButton()->click();
    QVERIFY(panel->searchLineEdit()->currentText().isEmpty());
    QCOMPARE(requests.count(), 2);
    QCOMPARE(window.findChild<QLabel*>("searchStatusLabel")->text(), QString("2 matches found"));
    panel->searchRefreshButton()->setChecked(true);
    panel->searchLineEdit()->setEditText("alpha");
    panel->searchButton()->click();
    QTRY_COMPARE(window.findChild<QLabel*>("searchStatusLabel")->text(), QString("2 matches found"));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Append));
    QCOMPARE(file.write("ERROR alpha\n"), qint64(12));
    file.close();
    QTRY_COMPARE_WITH_TIMEOUT(TranslationCrawlerAccess::searchObject(*crawler)->getNbLine().get(), 3, 10000);
    // The worker updates data before its queued UI notification is delivered.
    QTRY_VERIFY(window.findChild<QLabel*>("searchStatusLabel")->text().endsWith("matches found")
                && window.findChild<QLabel*>("searchStatusLabel")->text() != QString("2 matches found"));
    QCOMPARE(window.findChild<QLabel*>("searchStatusLabel")->text(), QString("3 matches found"));
}

void ApplicationTranslationTest::opensAndSearchesLargeLog()
{
    QCOMPARE(MainWindow::installLanguage(QStringLiteral("en")), 0);
    const QString previousStyle = QApplication::style()->objectName();
    const auto previousPalette = QApplication::palette();
    const auto previousFluent = qApp->property("zzlogg.fluentUi");
    auto& theme = testTheme();
    const auto previousMode = theme.mode();
    auto restoreStyle = qScopeGuard([&] {
        QApplication::setStyle(previousStyle);
        QApplication::setPalette(previousPalette);
        qApp->setProperty("zzlogg.fluentUi", previousFluent);
        theme.setMode(previousMode);
    });
    theme.setMode(ZzFluentUI::ZzThemeMode::Dark);
    qApp->setProperty("zzlogg.fluentUi", true);
    QApplication::setStyle(new ZzFluentUI::ZzFluentStyle(&theme));
    QTemporaryDir logs;
    QVERIFY(logs.isValid());
    const QString path = logs.filePath("large.log");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray block = QByteArray("2026-09-07 ERROR connection refused request=1234567890 service=sample\n")
        + QByteArray("2026-09-07 INFO normal response request=1234567890 service=sample\n").repeated(1023);
    for (int i = 0; i < 2048; ++i)
        QCOMPARE(file.write(block), qint64(block.size()));
    const qint64 bytes = file.size();
    file.close();
    auto session = std::make_shared<Session>();
    MainWindow window(WindowSession(session, "large-log", 0), UiThemeContext{testTheme()});
    window.resize(1280, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QElapsedTimer timer;
    timer.start();
    window.loadFileNonInteractive(path);
    auto* tabs = window.findChild<TabbedCrawlerWidget*>("documentTabs");
    QVERIFY(tabs);
    QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 1, 60000);
    auto* crawler = qobject_cast<CrawlerWidget*>(tabs->currentWidget());
    QVERIFY(crawler);
    QTRY_VERIFY_WITH_TIMEOUT(TranslationCrawlerAccess::loadingFinished(*crawler), 60000);
    const auto openMs = timer.elapsed();
    QVERIFY(crawler->findChild<SearchPanel*>("searchPanel"));
    auto* edit = crawler->findChild<QComboBox*>("mainSearchEdit");
    auto* button = crawler->findChild<QToolButton*>("mainSearchButton");
    auto* info = window.findChild<QLabel*>("searchStatusLabel");
    QVERIFY(edit);
    QVERIFY(button);
    QVERIFY(info);
    auto* benchmarkPanel = crawler->findChild<SearchPanel*>("searchPanel");
    benchmarkPanel->matchCaseButton()->setChecked(true);
    benchmarkPanel->useRegexpButton()->setChecked(false);
    benchmarkPanel->booleanButton()->setChecked(false);
    benchmarkPanel->inverseButton()->setChecked(false);
    edit->setCurrentText("ERROR");
    timer.restart();
    button->click();
    QTRY_COMPARE_WITH_TIMEOUT(info->text(), QStringLiteral("2048 matches found"), 60000);
    const auto searchMs = timer.elapsed();
    auto* mainView = crawler->findChild<LogMainView*>();
    QVERIFY(mainView);
    auto* scroll = mainView->verticalScrollBar();
    QVERIFY(scroll->maximum() > 0);
    const int settleMs = qEnvironmentVariableIntValue("ZZLOGG_SCROLL_SETTLE_MS");
    QVERIFY(settleMs >= 0 && settleMs <= 2000);
    const int requestedSteps = qEnvironmentVariableIntValue("ZZLOGG_SCROLL_STEPS");
    const int scrollSteps = requestedSteps == 0 ? 100 : requestedSteps;
    QVERIFY(scrollSteps >= 100 && scrollSteps <= 10000);
    const auto motion = qEnvironmentVariable("ZZLOGG_SCROLL_MOTION", "jump");
    QVERIFY(motion == "jump" || motion == "line");
    QVERIFY(scroll->maximum() > scrollSteps);
    scroll->setValue(0);
    mainView->viewport()->repaint();
    QApplication::processEvents();
    if (settleMs > 0)
        QTest::qWait(settleMs);
    qInfo("Scroll probe: settle_ms=%d, steps=%d", settleMs, scrollSteps);
    qInfo("Scroll motion: %s", qPrintable(motion));
    struct PaintCounter final : QObject {
        int count = 0;
        bool eventFilter(QObject*, QEvent* event) override
        {
            if (event->type() == QEvent::Paint)
                ++count;
            return false;
        }
    } paintCounter;
    mainView->viewport()->installEventFilter(&paintCounter);
    qint64 setValueNs = 0, repaintNs = 0, eventsNs = 0;
    QElapsedTimer segmentTimer;
    timer.restart();
    for (int i = 1; i <= scrollSteps; ++i) {
        segmentTimer.start();
        scroll->setValue(motion == "line" ? i
            : static_cast<int>(qint64(scroll->maximum()) * i / scrollSteps));
        setValueNs += segmentTimer.nsecsElapsed();
        segmentTimer.restart();
        mainView->viewport()->repaint();
        repaintNs += segmentTimer.nsecsElapsed();
        segmentTimer.restart();
        QApplication::processEvents();
        eventsNs += segmentTimer.nsecsElapsed();
    }
    const auto scrollMs = timer.elapsed();
    qInfo("Scroll segments: set_value_ns=%lld, repaint_ns=%lld, events_ns=%lld",
          static_cast<long long>(setValueNs), static_cast<long long>(repaintNs),
          static_cast<long long>(eventsNs));
    QVERIFY(paintCounter.count >= scrollSteps);
    qInfo("Large log: viewport=%dx%d, dpr=%.2f, paint_events=%d",
          mainView->viewport()->width(), mainView->viewport()->height(),
          mainView->devicePixelRatioF(), paintCounter.count);
    qInfo("Large log: bytes=%lld, lines=2097152, open_ms=%lld, search_ms=%lld, scroll_ms=%lld",
          static_cast<long long>(bytes), static_cast<long long>(openMs),
          static_cast<long long>(searchMs),
          static_cast<long long>(scrollMs));
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS memory{};
    memory.cb = sizeof(memory);
    QVERIFY(K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)));
    qInfo("Large log: peak_working_set_bytes=%llu",
          static_cast<unsigned long long>(memory.PeakWorkingSetSize));
#endif
    auto* panel = crawler->findChild<SearchPanel*>("searchPanel");
    QSignalSpy stops(panel, &SearchPanel::stopRequested);
    edit->setCurrentText("response");
    button->click();
    QVERIFY(panel->stopButton()->isEnabled());
    panel->stopButton()->click();
    QCOMPARE(stops.count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(panel->stopButton()->isHidden(), 60000);
    edit->setCurrentText("ERROR");
    button->click();
    QTRY_COMPARE_WITH_TIMEOUT(info->text(), QStringLiteral("2048 matches found"), 60000);
}

int main( int argc, char* argv[] )
{
    QStandardPaths::setTestModeEnabled( true );
    QApplication app( argc, argv );
    app.setOrganizationName( QStringLiteral( "zzlogg-application-translation-test" ) );
    app.setApplicationName( QStringLiteral( "zzlogg-application-translation-test-20260903" ) );
    QTemporaryDir settingsDirectory;
    QString storageError;
    if ( !settingsDirectory.isValid()
         || !StorageContext::install( { StorageMode::CustomDirectory, settingsDirectory.path(),
                                        settingsDirectory.filePath( QStringLiteral( "storage.ini" ) ),
                                        true },
                                      &storageError ) ) {
        qCritical().noquote() << storageError;
        return 1;
    }
    auto& config = Configuration::getSynced();
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // Match tests/ui/qtests_main.cpp: native events can miss rapid fixture writes.
    // Keep the real file watcher and exercise its polling fallback as well.
    config.setPollingEnabled(true);
    config.setPollIntervalMs(1000);
#else
    Q_UNUSED(config);
#endif
    SavedSearches::getSynced();
    RecentFiles::getSynced();

    ApplicationTranslationTest test;
    return QTest::qExec( &test, argc, argv );
}

#include "applicationtranslationtest.moc"
