#include <QFile>
#include <QPointer>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

#include "configuration.h"
#include "crawlerwidget.h"
#include "documentworkspace.h"
#include "logdataworker.h"
#include "logfiltereddata.h"
#include "searchpanel.h"
#include "quickfindmux.h"
#include "savedsearches.h"
#include "session.h"
#include "sessioninfo.h"
#include "signalmux.h"
#include "storagecontext.h"

struct WorkspaceCrawlerAccess {};

template <>
struct CrawlerWidget::access_by<WorkspaceCrawlerAccess> {
    static LinesCount matches( const CrawlerWidget* crawler )
    {
        return crawler->logFilteredData_->getNbMatches();
    }
    static bool loadingFinished( const CrawlerWidget* crawler )
    {
        return !crawler->loadingInProgress_;
    }
};

class DocumentWorkspaceTest final : public QObject {
    Q_OBJECT
Q_SIGNALS:
    void followRequested( bool enabled );
private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY( settings_.isValid() );
        QVERIFY( StorageContext::install( { StorageMode::CustomDirectory, settings_.path(),
                                            settings_.filePath( "storage.ini" ), true } ) );
        Configuration::getSynced();
        SavedSearches::getSynced();
        SessionInfo::getSynced();
    }

    void syntaxPreservesCrLfContinuation()
    {
        QTemporaryDir files;
        QFile file(files.filePath("continued.cpp"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("// continued comment \\\r\nint comment;\r\nint code;\r\n");
        file.close();
        auto session = std::make_shared<Session>();
        WindowSession window(session, "syntax-crlf", 0);
        SignalMux mux;
        QuickFindMux quickFind(window.getQuickFindPattern());
        DocumentWorkspace workspace(window, mux, quickFind);
        auto* document = workspace.openDocument(file.fileName());
        QVERIFY(document);
        auto* syntax = document->findChild<CodeSyntax*>();
        QVERIFY(syntax);
        QTRY_VERIFY(!syntax->formats(1, false).isEmpty());
        QCOMPARE(syntax->formats(1, false).size(), 1);
        const auto comment = syntax->formats(1, false).front().color;
        QTRY_VERIFY(!syntax->formats(2, false).isEmpty());
        QVERIFY(syntax->formats(2, false).front().color != comment);
        workspace.closeDocument(0);
    }

    void syntaxSelectionSurvivesContext()
    {
        QTemporaryDir files;
        auto session = std::make_shared<Session>();
        WindowSession window(session, "syntax-workspace", 0);
        SignalMux mux;
        QuickFindMux quickFind(window.getQuickFindPattern());
        DocumentWorkspace workspace(window, mux, quickFind);
        auto* first = workspace.openDocument(makeLog(files, "a.cpp"));
        QVERIFY(first);
        QCOMPARE(first->syntaxLanguage(), QString("auto"));
        auto* syntax = first->findChild<CodeSyntax*>();
        QVERIFY(syntax);
        QCOMPARE(syntax->definitionName(), QString("C++"));
        first->setSyntaxLanguage("java");
        const auto context = first->context()->toString();
        auto* second = workspace.openDocument(makeLog(files, "b.json"), context);
        QVERIFY(second);
        QCOMPARE(second->syntaxLanguage(), QString("java"));
        QCOMPARE(second->findChild<CodeSyntax*>()->definitionName(), QString("Java"));
        second->setViewContext("{}");
        QCOMPARE(second->syntaxLanguage(), QString("auto"));
        QCOMPARE(second->findChild<CodeSyntax*>()->definitionName(), QString("JSON"));
        workspace.closeDocument(0);
        workspace.closeDocument(0);
    }

    void wholeWordSearchAndContext()
    {
        QTemporaryDir files;
        QFile file(files.filePath("words.log"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("ERROR\nMYERROR\nERROR_CODE\nERROR2\n[ERROR]\nerror\n");
        file.close();
        auto session = std::make_shared<Session>();
        WindowSession window(session, "whole-word", 0);
        SignalMux mux;
        QuickFindMux quickFind(window.getQuickFindPattern());
        DocumentWorkspace workspace(window, mux, quickFind);
        auto* document = workspace.openDocument(file.fileName(), "{\"WW\":true,\"RE\":false}");
        QVERIFY(document);
        QTRY_VERIFY(CrawlerWidget::access_by<WorkspaceCrawlerAccess>::loadingFinished(document));
        auto* panel = document->findChild<SearchPanel*>();
        QVERIFY(panel);
        panel->searchRefreshButton()->setChecked(false);
        panel->searchLineEdit()->setEditText("ERROR");
        panel->searchButton()->click();
        QTRY_VERIFY(!panel->stopButton()->isEnabled());
        QCOMPARE(CrawlerWidget::access_by<WorkspaceCrawlerAccess>::matches(document), 2_lcount);
        auto* wholeWord = panel->findChild<QToolButton*>("wholeWordButton");
        QVERIFY(wholeWord);
        QVERIFY(wholeWord->isChecked());
        const auto context = document->context()->toString();
        wholeWord->click();
        panel->searchButton()->click();
        QTRY_VERIFY(!panel->stopButton()->isEnabled());
        QCOMPARE(CrawlerWidget::access_by<WorkspaceCrawlerAccess>::matches(document), 5_lcount);
        // Same text, different boundary setting must not reuse the wrong cached results.
        document->setViewContext(context);
        QVERIFY(wholeWord->isChecked());
        panel->searchButton()->click();
        QTRY_VERIFY(!panel->stopButton()->isEnabled());
        QCOMPARE(CrawlerWidget::access_by<WorkspaceCrawlerAccess>::matches(document), 2_lcount);
        auto* second = workspace.openDocument(makeLog(files, "second.log"), context);
        QVERIFY(second);
        auto* restored = second->findChild<QToolButton*>("wholeWordButton");
        QVERIFY(restored);
        QVERIFY(restored->isChecked());
        second->setViewContext("{}");
        QVERIFY(!restored->isChecked());
        workspace.setCurrentIndex(0);
        QVERIFY(wholeWord->isChecked());
        workspace.closeDocument(0);
        workspace.closeDocument(0);
    }

    void closesInactiveAndLastDocumentThenReopens()
    {
        QTemporaryDir files;
        const auto a = makeLog( files, "a.log" );
        const auto b = makeLog( files, "b.log" );
        QVERIFY( !a.isEmpty() );
        QVERIFY( !b.isEmpty() );
        auto session = std::make_shared<Session>();
        WindowSession window( session, "close-workspace", 0 );
        SignalMux mux;
        QuickFindMux quickFind( window.getQuickFindPattern() );
        DocumentWorkspace workspace( window, mux, quickFind );
        QPointer<CrawlerWidget> first = workspace.openDocument( a );
        QPointer<CrawlerWidget> second = workspace.openDocument( b );
        QVERIFY( first );
        QVERIFY( second );
        QCOMPARE( workspace.currentDocument(), second.data() );
        QCOMPARE( workspace.closeDocument( 0 ), a );
        QCOMPARE( workspace.currentDocument(), second.data() );
        QVERIFY( !session->getViewIfOpen( a ) );
        QCOMPARE( workspace.closeDocument( 0 ), b );
        QCOMPARE( workspace.count(), 0 );
        QVERIFY( !workspace.currentDocument() );
        QVERIFY( window.openedFiles().empty() );
        QCoreApplication::sendPostedEvents( nullptr, QEvent::DeferredDelete );
        QVERIFY( first.isNull() );
        QVERIFY( second.isNull() );
        quickFind.searchForward();
        QCOMPARE( workspace.closeDocument( -1 ), QString{} );
        QVERIFY( workspace.openDocument( a ) );
        QCOMPARE( workspace.count(), 1 );
        workspace.closeDocument( 0 );
    }

    void routesActionsOnlyToActiveDocument()
    {
        QTemporaryDir files;
        auto session = std::make_shared<Session>();
        WindowSession window( session, "route-workspace", 0 );
        SignalMux mux;
        QuickFindMux quickFind( window.getQuickFindPattern() );
        DocumentWorkspace workspace( window, mux, quickFind );
        mux.connect( this, SIGNAL( followRequested( bool ) ), SIGNAL( followSet( bool ) ) );
        auto* first = workspace.openDocument( makeLog( files, "a.log" ) );
        auto* second = workspace.openDocument( makeLog( files, "b.log" ) );
        QVERIFY( first );
        QVERIFY( second );
        QSignalSpy firstFollow( first, &CrawlerWidget::followSet );
        QSignalSpy secondFollow( second, &CrawlerWidget::followSet );
        Q_EMIT followRequested( true );
        QCOMPARE( firstFollow.count(), 0 );
        QCOMPARE( secondFollow.count(), 1 );
        workspace.setCurrentIndex( 0 );
        Q_EMIT followRequested( false );
        QCOMPARE( firstFollow.count(), 1 );
        QCOMPARE( secondFollow.count(), 1 );
        workspace.closeDocument( 0 );
        workspace.closeDocument( 0 );
        Q_EMIT followRequested( true );
        QCOMPARE( firstFollow.count(), 1 );
        QCOMPARE( secondFollow.count(), 1 );
    }

    void restoresInactiveDocumentFailureStatus()
    {
        QTemporaryDir files;
        auto session = std::make_shared<Session>();
        WindowSession window( session, "loading-status-workspace", 0 );
        SignalMux mux;
        QuickFindMux quickFind( window.getQuickFindPattern() );
        DocumentWorkspace workspace( window, mux, quickFind );
        auto* first = workspace.openDocument( makeLog( files, "first.log" ) );
        auto* second = workspace.openDocument( makeLog( files, "second.log" ) );
        QVERIFY( first );
        QVERIFY( second );
        QTRY_VERIFY( CrawlerWidget::access_by<WorkspaceCrawlerAccess>::loadingFinished( first ) );
        QTRY_VERIFY( CrawlerWidget::access_by<WorkspaceCrawlerAccess>::loadingFinished( second ) );

        QList<LoadingStatus> reported;
        connect( first, &CrawlerWidget::loadingFinished, this,
                 [ & ]( LoadingStatus status ) { reported.append( status ); } );
        QVERIFY( QMetaObject::invokeMethod( first, "loadingFinishedHandler", Qt::DirectConnection,
                                            Q_ARG( LoadingStatus, LoadingStatus::Interrupted ) ) );
        QCOMPARE( reported.last(), LoadingStatus::Interrupted );
        reported.clear();

        QList<CrawlerWidget*> activated;
        connect( &workspace, &DocumentWorkspace::currentDocumentChanged, this,
                 [ & ]( CrawlerWidget* document ) { activated.append( document ); } );
        connect( first, &CrawlerWidget::loadingFinished, this,
                 [ & ]( LoadingStatus status ) {
                     if ( status == LoadingStatus::Interrupted )
                         workspace.closeDocument( workspace.indexOf( first ) );
                 } );
        workspace.setCurrentIndex( 0 );
        QCOMPARE( reported.size(), 1 );
        QCOMPARE( reported.first(), LoadingStatus::Interrupted );
        QCOMPARE( workspace.currentDocument(), second );
        QCOMPARE( activated.size(), 1 );
        QCOMPARE( activated.first(), second );
    }

    void notifiesHostAfterActionRouting()
    {
        QTemporaryDir files;
        auto session = std::make_shared<Session>();
        WindowSession window( session, "notify-workspace", 0 );
        SignalMux mux;
        QuickFindMux quickFind( window.getQuickFindPattern() );
        DocumentWorkspace workspace( window, mux, quickFind );
        mux.connect( this, SIGNAL( followRequested( bool ) ), SIGNAL( followSet( bool ) ) );
        auto* first = workspace.openDocument( makeLog( files, "a.log" ) );
        auto* second = workspace.openDocument( makeLog( files, "b.log" ) );
        QVERIFY( first );
        QVERIFY( second );
        QSignalSpy firstFollow( first, &CrawlerWidget::followSet );
        QSignalSpy secondFollow( second, &CrawlerWidget::followSet );
        int notifications = 0;
        connect( &workspace, &DocumentWorkspace::currentDocumentChanged, this,
                 [ & ]( CrawlerWidget* document ) {
                     QCOMPARE( document, workspace.currentDocument() );
                     ++notifications;
                     Q_EMIT followRequested( true );
                 } );
        workspace.setCurrentIndex( 0 );
        QCOMPARE( firstFollow.count(), 1 );
        QCOMPARE( secondFollow.count(), 0 );
        workspace.closeDocument( 0 );
        QCOMPARE( firstFollow.count(), 1 );
        QCOMPARE( secondFollow.count(), 1 );
        workspace.closeDocument( 0 );
        QCOMPARE( notifications, 3 );
        QCOMPARE( secondFollow.count(), 1 );
    }

    void workerShutdownAfterDispatch_data()
    {
        QTest::addColumn<int>( "operation" );
        QTest::newRow( "full-index" ) << 0;
        QTest::newRow( "partial-index" ) << 1;
        QTest::newRow( "change-check" ) << 2;
        QTest::newRow( "back-to-back" ) << 3;
    }

    void workerShutdownAfterDispatch()
    {
        QFETCH( int, operation );
        QTemporaryDir files;
        const auto path = makeLog( files, "shutdown.log" );
        // No event-loop wait between dispatch and destruction: the runnable
        // may still be waiting for its startup lock when shutdown begins.
        for ( int attempt = 0; attempt < 100; ++attempt ) {
            LogDataWorker worker( std::make_shared<IndexingData>() );
            worker.attachFile( path );
            switch ( operation ) {
            case 0: worker.indexAll(); break;
            case 1: worker.indexAdditionalLines(); break;
            case 2: worker.checkFileChanges(); break;
            case 3:
                worker.indexAll();
                worker.indexAdditionalLines();
                worker.checkFileChanges();
                worker.indexAll();
                break;
            }
        }
    }

    void destroyingNonemptyWorkspaceUnregistersDocuments()
    {
        QTemporaryDir files;
        const auto path = makeLog( files, "destruction.log" );
        auto session = std::make_shared<Session>();
        WindowSession window( session, "destroy-workspace", 0 );
        SignalMux mux;
        QuickFindMux quickFind( window.getQuickFindPattern() );
        QPointer<CrawlerWidget> document;
        int destroyedNotifications = 0;
        {
            DocumentWorkspace workspace( window, mux, quickFind );
            connect(&workspace, &QObject::destroyed, this,
                    [&] { ++destroyedNotifications; });
            document = workspace.openDocument( path );
            QVERIFY( document );
        }
        QVERIFY( document.isNull() );
        QCOMPARE(destroyedNotifications, 1);
        QVERIFY( !session->getViewIfOpen( path ) );
        QVERIFY( window.openedFiles().empty() );
        quickFind.searchForward();
        DocumentWorkspace next( window, mux, quickFind );
        QVERIFY( next.openDocument( path ) );
    }

    void preservesReorderedSession()
    {
#ifndef Q_OS_WIN
        // Session save/restore with live widgets hangs on the Linux offscreen
        // runner (300s timeout); tracked as a follow-up. Windows covers it.
        QSKIP( "hangs on Linux offscreen CI" );
#endif
        QTemporaryDir files;
        const auto a = makeLog( files, "a.log" );
        const auto b = makeLog( files, "b.log" );
        const QString id = "ordered-workspace";
        {
            auto session = std::make_shared<Session>();
            WindowSession window( session, id, 0 );
            SignalMux mux;
            QuickFindMux quickFind( window.getQuickFindPattern() );
            DocumentWorkspace workspace( window, mux, quickFind );
            auto* first = workspace.openDocument( a );
            auto* second = workspace.openDocument( b );
            QVERIFY( first );
            QVERIFY( second );
            auto* firstCase = first->findChild<QToolButton*>( "matchCaseButton" );
            auto* secondCase = second->findChild<QToolButton*>( "matchCaseButton" );
            QVERIFY( firstCase );
            QVERIFY( secondCase );
            firstCase->setChecked( false );
            secondCase->setChecked( true );
            workspace.findChild<CrawlerTabBar*>()->moveTab( 1, 0 );
            workspace.saveDocuments( QByteArray( "geometry" ) );
            const auto saved = SessionInfo::get().openFiles( id );
            QCOMPARE( saved.size(), size_t( 2 ) );
            QCOMPARE( saved[ 0 ].fileName, b );
            QCOMPARE( saved[ 1 ].fileName, a );
            workspace.closeDocument( 0 );
            workspace.closeDocument( 0 );
        }
        auto session = std::make_shared<Session>();
        WindowSession window( session, id, 0 );
        SignalMux mux;
        QuickFindMux quickFind( window.getQuickFindPattern() );
        DocumentWorkspace workspace( window, mux, quickFind );
        QCOMPARE( workspace.restoreDocuments().size(), qsizetype( 2 ) );
        QCOMPARE( window.getFilename( qobject_cast<CrawlerWidget*>( workspace.widget( 0 ) ) ), b );
        QCOMPARE( window.getFilename( qobject_cast<CrawlerWidget*>( workspace.widget( 1 ) ) ), a );
        QCOMPARE( window.getFilename( workspace.currentDocument() ), a );
        auto* restoredCase = workspace.widget( 0 )->findChild<QToolButton*>( "matchCaseButton" );
        QVERIFY( restoredCase );
        QVERIFY( restoredCase->isChecked() );
        workspace.closeDocument( 0 );
        workspace.closeDocument( 0 );
    }

private:
    static QString makeLog( const QTemporaryDir& dir, const char* name )
    {
        QFile file( dir.filePath( name ) );
        if ( !file.open( QIODevice::WriteOnly ) || file.write( "first line\nsecond line\n" ) < 0 )
            return {};
        return file.fileName();
    }
    QTemporaryDir settings_;
};

QTEST_MAIN( DocumentWorkspaceTest )
#include "documentworkspacetest.moc"
