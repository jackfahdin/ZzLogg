/*
 * Copyright (C) 2016 -- 2019 Anton Filimonov and other contributors
 *
 * This file is part of klogg.
 *
 * klogg is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * klogg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with klogg.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef KLOGG_KLOGGAPP_H
#define KLOGG_KLOGGAPP_H

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <qapplication.h>
#include <stack>
#include <stdexcept>

#include <QApplication>
#include <vector>

#include <QCborValue>

#include <QDir>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QMessageBox>
#include <QNetworkProxyFactory>
#include <QUuid>

#ifdef Q_OS_MAC
#include <QFileOpenEvent>
#endif

#include "configuration.h"
#include "applicationrunner.h"
#include "applicationupdateguard.h"
#include "applicationupdatehandoff.h"
#include "applicationupdatesession.h"
#include "zzlogg/updateqt/systempackageinstaller.h"
#ifdef Q_OS_WIN
#include "portableupdateinstaller.h"
#endif
#ifdef ZZLOGG_HAS_SPARKLE
#include "macupdatecontroller.h"
#endif
#include "klogg_version.h"
#include "log.h"
#include "logger.h"
#include "persistentinfo.h"
#include "session.h"
#include "uuid.h"

#include <kdsingleapplication.h>

#include "mainwindow.h"
#include "messagereceiver.h"
#include "storagecontext.h"
#include "updatecheckdialog.h"
#include "zzlogg/updateqt/updateservice.h"
#include "zzlogg/updateqt/updatedownloadservice.h"
#include "zzlogg/updateqt/updatecachepaths.h"
#include "zzlogg/updateqt/currentinstallation.h"
#include "zzlogg/updateqt/osversion.h"
#include "zzlogg/updateqt/installationidentity.h"
#include "zzlogg/update/releaseidentity.h"
#include "zzlogg_brand.h"

class KloggApp : public QApplication {

    Q_OBJECT

  public:
    KloggApp( int& argc, char* argv[] )
        : QApplication( argc, argv)
    {
        QFontDatabase::addApplicationFont( ":/fonts/DejaVuSansMono.ttf" );

        QNetworkProxyFactory::setUseSystemConfiguration( true );

        qRegisterMetaType<LoadingStatus>( "LoadingStatus" );
        qRegisterMetaType<LinesCount>( "LinesCount" );
        qRegisterMetaType<LineNumber>( "LineNumber" );
        qRegisterMetaType<std::vector<LineNumber>>( "std::vector<LineNumber>" );
        qRegisterMetaType<klogg::vector<LineNumber>>( "klogg::vector<LineNumber>" );
        qRegisterMetaType<LineLength>( "LineLength" );
        qRegisterMetaType<Portion>( "Portion" );
        qRegisterMetaType<Selection>( "Selection" );
        qRegisterMetaType<QFNotification>( "QFNotification" );
        qRegisterMetaType<QFNotificationReachedEndOfFile>( "QFNotificationReachedEndOfFile" );
        qRegisterMetaType<QFNotificationReachedBegininningOfFile>(
            "QFNotificationReachedBegininningOfFile" );
        qRegisterMetaType<QFNotificationProgress>( "QFNotificationProgress" );
        qRegisterMetaType<QFNotificationInterrupted>( "QFNotificationInterrupted" );
        qRegisterMetaType<QuickFindMatcher>( "QuickFindMatcher" );

        if ( singleApplication_.isPrimaryInstance() ) {
            QObject::connect( &singleApplication_, &KDSingleApplication::messageReceived, &messageReceiver_,
                              &MessageReceiver::receiveMessage, Qt::QueuedConnection );

            QObject::connect( &messageReceiver_, &MessageReceiver::loadFile, this,
                              &KloggApp::loadFileNonInteractive );

        }
    }

    bool isSecondary() const {
        return !singleApplication_.isPrimaryInstance();
    }

    qint64 primaryPid() const {
        return singleApplication_.primaryPid();
    }

    struct VerifiedUpdateOffer {
        QString packagePath;
        QString releaseVersion;
        QString installRoot;
        quint64 packageSize = 0;
        QString packageSha256;
    };

    // Verified installer package (3B.2 output), release version, install root,
    // and manifest-anchored bytes for a handoff request. Empty unless verified;
    // data only, never execution authority by itself.
    VerifiedUpdateOffer verifiedUpdateOffer() const
    {
        VerifiedUpdateOffer offer;
        if ( !updateDownloadService_
             || updateDownloadService_->snapshot().status
                    != zzlogg::updateqt::DownloadStatus::Verified ) {
            return offer;
        }
        const auto installation = updateInstallation();
        if ( installation.kind != zzlogg::updateqt::InstallationKind::Registered ) {
            return offer;
        }
        offer.packagePath = updateDownloadService_->snapshot().verifiedPath;
        offer.installRoot = installation.installRoot;
        if ( updateService_ && updateService_->snapshot().decision
             && updateService_->snapshot().decision->artifact ) {
            const auto& artifact = *updateService_->snapshot().decision->artifact;
            offer.packageSize = artifact.size;
            offer.packageSha256 = QString::fromStdString( artifact.sha256 );
        }
        if ( updateService_ && updateService_->snapshot().release ) {
            const auto& release = updateService_->snapshot().release->manifest().version;
            offer.releaseVersion = QString( "%1.%2.%3" )
                                       .arg( release.year, 2, 10, QChar( '0' ) )
                                       .arg( release.month, 2, 10, QChar( '0' ) )
                                       .arg( release.patch, 2, 10, QChar( '0' ) );
        }
        return offer;
    }

    // Installation activity lease for this process. runKloggApplication enters
    // it before any single-instance forwarding; the update handoff UI drives
    // reserve/cancel from the UI thread.
    ApplicationUpdateGuard& updateGuard() {
        return updateGuard_;
    }

  Q_SIGNALS:
    // Involuntary exit-preparation loss: a prepared participant was destroyed
    // and the preparation has already been cancelled. An explicit
    // cancelApplicationExitPreparation() is not a loss and stays silent.
    void applicationExitPreparationLost();

  public:

    void sendFilesToPrimaryInstance( std::vector<QString> filenames )
    {
#ifdef Q_OS_WIN
        // TODO: fix pid passing
        ::AllowSetForegroundWindow( static_cast<DWORD>( primaryPid() ) );
#endif

        QTimer::singleShot( 100, [ files = std::move( filenames ), this ] {
            QStringList filesToOpen;
            std::copy( files.cbegin(), files.cend(), std::back_inserter( filesToOpen ) );

            QVariantMap data;
            data.insert( "version", kloggVersion() );
            data.insert( "files", QVariant{ filesToOpen } );

            auto cbor = QCborValue::fromVariant( data );
            singleApplication_.sendMessageWithTimeout( cbor.toCbor(), 5000 );

            QTimer::singleShot( 100, this, &QApplication::quit );
        } );
    }


    using MainWindowFactory = std::function<MainWindow*(WindowSession)>;
    void setMainWindowFactory(MainWindowFactory factory) {
        mainWindowFactory_ = std::move(factory);
    }
    // Final teardown after the event loop, before releasing the shared theme.
    void destroyMainWindows() {
        const auto windows = ownedWindows_;
        ownedWindows_.clear();
        mainWindows_.clear();
        activeWindows_ = {};
        for (const auto& window : windows) delete window.data();
    }
    QList<MainWindow*> mainWindows() const
    {
        QList<MainWindow*> result;
        for ( const auto& entry : mainWindows_ ) {
            result.push_back( entry.second );
        }
        return result;
    }

    MainWindow* reloadSession()
    {
        if ( exitPreparationState_ != ExitPreparationState::Idle ) return nullptr;
        if ( !session_ ) {
            session_ = std::make_shared<Session>();
        }

        for ( auto&& windowSession : session_->windowSessions() ) {
            auto w = newWindow( std::move( windowSession ) );
            w->reloadGeometry();
            w->reloadSession();
            w->show();
        }

        if ( mainWindows_.empty() ) {
            auto w = newWindow();
            w->show();
        }

        return mainWindows_.back().second;
    }

    void clearInactiveSessions()
    {
        if ( exitPreparationState_ != ExitPreparationState::Idle ) return;
        LOG_INFO << "Clear inactive sessions";

        auto existingSessions = session_->windowSessions();
        existingSessions.erase( std::remove_if( existingSessions.begin(), existingSessions.end(),
                                                [ this ]( const auto& session ) {
                                                    return std::any_of(
                                                        mainWindows_.begin(), mainWindows_.end(),
                                                        [ &session ]( const auto& window ) {
                                                            return window.first.windowId()
                                                                   == session.windowId();
                                                        } );
                                                } ),
                                existingSessions.end() );

        for ( auto& session : existingSessions ) {
            session.close();
        }
    }

    MainWindow* newWindow()
    {
        if ( exitPreparationState_ != ExitPreparationState::Idle ) {
            LOG_WARNING << "Window creation rejected while application exit is prepared";
            return nullptr;
        }
        if ( !session_ ) {
            session_ = std::make_shared<Session>();
        }

        const auto previousSessions = session_->windowSessions();

        QByteArray geometry;
        if ( !previousSessions.empty() ) {
            previousSessions.back().restoreGeometry( &geometry );
        }

        auto window = newWindow( { session_, generateIdFromUuid(), nextWindowIndex() } );
        logWindowAction( *window, "restore-new-window-geometry" );
        window->restoreGeometry( geometry );

        return window;
    }

    void loadFileNonInteractive( const QString& file )
    {
        if ( exitPreparationState_ != ExitPreparationState::Idle ) {
            LOG_WARNING << "File request rejected while application exit is prepared: " << file;
            return;
        }
        while ( !activeWindows_.empty() && activeWindows_.top().isNull() ) {
            activeWindows_.pop();
        }

        if ( activeWindows_.empty() ) {
            newWindow();
        }

        activeWindows_.top()->loadFileNonInteractive( file );
    }

    // Preparation owns the saved session snapshot until explicitly cancelled or committed.
    // No event loop is entered between commit preflight and closing the participants.
    bool prepareApplicationExit()
    {
        if ( exitPreparationState_ != ExitPreparationState::Idle ) return false;
        previousExitRequested_ = session_ && session_->exitRequested();
        exitPreparationState_ = ExitPreparationState::Preparing;
        preparedWindows_.clear();
        for ( auto it = mainWindows_.crbegin(); it != mainWindows_.crend(); ++it ) {
            preparedWindows_.append( it->second );
        }
        const auto participants = preparedWindows_;
        for ( const auto& window : participants ) {
            if ( exitPreparationState_ != ExitPreparationState::Preparing ) return false;
            if ( !window || !window->prepareForApplicationExit() ) {
                cancelApplicationExitPreparation();
                return false;
            }
        }
        if ( exitPreparationState_ != ExitPreparationState::Preparing ) return false;
        if ( session_ ) {
            auto& settings = PersistentInfo::getSettings( session_settings{} );
            settings.sync();
            if ( settings.status() != QSettings::NoError
                 || property( "zzlogg.test.failSessionSync" ).toBool() ) {
                cancelApplicationExitPreparation();
                return false;
            }
        }
        exitPreparationState_ = ExitPreparationState::Prepared;
        return true;
    }

    void cancelApplicationExitPreparation()
    {
        if ( exitPreparationState_ == ExitPreparationState::Idle
             || exitPreparationState_ == ExitPreparationState::Cancelling
             || exitPreparationState_ == ExitPreparationState::Committing ) return;
        exitPreparationState_ = ExitPreparationState::Cancelling;
        const auto participants = preparedWindows_;
        preparedWindows_.clear();
        for ( const auto& window : participants ) {
            if ( window ) window->cancelApplicationExitPreparation();
        }
        if ( session_ ) session_->setExitRequested( previousExitRequested_ );
        exitPreparationState_ = ExitPreparationState::Idle;
    }

    bool isApplicationExitPrepared() const
    {
        return exitPreparationState_ == ExitPreparationState::Prepared;
    }

    bool commitApplicationExit()
    {
        if ( !isApplicationExitPrepared() ) return false;
        const auto participants = preparedWindows_;
        for ( const auto& window : participants ) {
            if ( !window || !window->canCommitApplicationExit() ) {
                cancelApplicationExitPreparation();
                return false;
            }
        }
        exitPreparationState_ = ExitPreparationState::Committing;
        if ( session_ ) session_->setExitRequested( true );
        for ( const auto& window : participants ) {
            if ( !window || !window->commitPreparedApplicationExit() ) {
                exitPreparationState_ = ExitPreparationState::Prepared;
                cancelApplicationExitPreparation();
                return false;
            }
        }
        preparedWindows_.clear();
        exitPreparationState_ = ExitPreparationState::Idle;
        return true;
    }

    void startBackgroundTasks()
    {
        LOG_DEBUG << "startBackgroundTasks";
        ensureUpdateService();
    }

    bool event( QEvent* event ) override
    {
        if (event->type() == QEvent::Quit) {
            if (nativeInstallBusy_) { event->ignore(); return true; }
#ifdef ZZLOGG_HAS_SPARKLE
            if (macUpdateExitPrepared_ && isApplicationExitPrepared() && !commitApplicationExit()) {
                event->ignore(); return true;
            }
#endif
        }
#ifdef Q_OS_MAC
        if ( event->type() == QEvent::FileOpen ) {
            QFileOpenEvent* openEvent = static_cast<QFileOpenEvent*>( event );
            LOG_INFO << "File open request " << openEvent->file();

            if ( !isSecondary() ) {
                loadFileNonInteractive( openEvent->file() );
            }
            else {
                sendFilesToPrimaryInstance( { openEvent->file() } );
            }
        }

#endif
        return QApplication::event( event );
    }

  private:
    MainWindow* newWindow( WindowSession&& session )
    {
        std::unique_ptr<MainWindow> created(mainWindowFactory_
            ? mainWindowFactory_(session) : new MainWindow(session));
        if (!created) throw std::runtime_error("Main window factory returned null");
        mainWindows_.emplace_back(session, created.get());
        ownedWindows_.removeIf([](const auto& window) { return window.isNull(); });
        ownedWindows_.append(created.get());
        created.release();

        auto& window = mainWindows_.back().second;

        activeWindows_.push( QPointer<MainWindow>( window ) );

        LOG_INFO << "Window " << &window << " created";
        connect( window, &MainWindow::newWindow, this, [ this ] {
            if ( auto* createdWindow = newWindow() ) createdWindow->show();
        } );
        connect( window, &QObject::destroyed, this, [this, window] {
            mainWindows_.remove_if( [window]( const auto& entry ) {
                return entry.second == window;
            } );
            // QWidget emits destroyed before all of its children are gone. Never
            // restore actions on that half-destructed participant during rollback.
            const auto removed = preparedWindows_.removeIf( [window]( const auto& participant ) {
                return participant.isNull() || participant.data() == window;
            } );
            if ( removed && ( exitPreparationState_ == ExitPreparationState::Prepared
                              || exitPreparationState_ == ExitPreparationState::Preparing ) ) {
                cancelApplicationExitPreparation();
                Q_EMIT applicationExitPreparationLost();
            }
        } );
        connect( window, &MainWindow::windowActivated,
                 [ this, window ]() { onWindowActivated( *window ); } );
        connect( window, &MainWindow::windowClosed,
                 [ this, window ]() { onWindowClosed( *window ); } );
        connect( window, &MainWindow::exitRequested, [ this ] { exitApplication(); } );
        connect( window, &MainWindow::restartRequested,
                 [ this ] { restartApplication(); } );
        connect(window, &MainWindow::checkUpdatesRequested, this, [this, window] {
            requestManualUpdate(window);
        });
        connect(window, &MainWindow::updatePreferencesChanged, this, [this] {
            ensureUpdateService();
#ifdef ZZLOGG_HAS_SPARKLE
            if (macUpdater_ && macUpdater_->available()) {
                macUpdater_->setChannel(Configuration::get().updateChannel());
                if (singleApplication_.isPrimaryInstance() && Configuration::get().versionCheckingEnabled())
                    macUpdater_->checkForUpdates(false);
                return;
            }
#endif
            if (!updateService_) return;
            if(updateService_->snapshot().channel!=configuredUpdateChannel()) updateDownloadService_->invalidate();
            updateService_->setChannel(configuredUpdateChannel());
            updateService_->setAutomaticChecking(singleApplication_.isPrimaryInstance()
                && Configuration::get().versionCheckingEnabled());
        });

        return window;
    }

    void onWindowActivated( MainWindow& window )
    {
        LOG_INFO << "Window " << &window << " activated";
        activeWindows_.push( QPointer<MainWindow>( &window ) );
    }

    void onWindowClosed( MainWindow& window )
    {
        LOG_INFO << "Window " << &window << " closed";
        auto w = std::find_if( mainWindows_.begin(), mainWindows_.end(),
                               [ &window ]( const auto& p ) { return p.second == &window; } );

        if ( w != mainWindows_.end() ) {
            mainWindows_.erase( w );
            window.deleteLater();
        }
    }

    void exitApplication()
    {
        if (nativeInstallBusy_) return;
        LOG_INFO << "exit application";
        if ( !closeAllWindowsForApplicationExit() ) {
            return;
        }

        QTimer::singleShot( 100, this, &QCoreApplication::quit );
    }

    bool closeAllWindowsForApplicationExit()
    {
        return prepareApplicationExit() && commitApplicationExit();
    }

    void restartApplication()
    {
        if ( restartInProgress_ || exitPreparationState_ != ExitPreparationState::Idle ) {
            return;
        }
        restartInProgress_ = true;
        LOG_INFO << "restart application";
        if ( !closeAllWindowsForApplicationExit() ) {
            restartInProgress_ = false;
            if ( !property( "zzlogg.test.suppressRestartErrors" ).toBool() ) {
                QMessageBox::critical( nullptr, applicationDisplayName(),
                                       tr( "Unable to save the current session for restart." ) );
            }
            return;
        }
        logging::enableFileLogging( false );
        QCoreApplication::exit( ZzLoggRestartExitCode );
    }

    zzlogg::updateqt::Channel configuredUpdateChannel() const {
        return Configuration::get().updateChannel()=="preview"
            ? zzlogg::updateqt::Channel::Preview : zzlogg::updateqt::Channel::Stable;
    }

    zzlogg::updateqt::InstallationIdentity updateInstallation() const {
#ifdef Q_OS_LINUX
        return updateInstallation_.value_or(zzlogg::updateqt::InstallationIdentity{});
#else
        return zzlogg::updateqt::probeCurrentInstallation();
#endif
    }

    void requestManualUpdate(QWidget* window) {
        if (nativeInstallBusy_) return;
        ensureUpdateService();
#ifdef ZZLOGG_HAS_SPARKLE
        if (macUpdater_ && macUpdater_->available()) { macUpdater_->checkForUpdates(true); return; }
#endif
        if (!updateService_) { pendingUpdateWindow_ = window; return; }
        updateDownloadService_->invalidate();
        updateDialogDismissed_ = false;
        showUpdateDialog(window, true);
        updateService_->requestCheck(configuredUpdateChannel(), zzlogg::updateqt::CheckOrigin::Manual);
    }

    void ensureUpdateService() {
        using namespace zzlogg::updateqt;
#ifdef ZZLOGG_HAS_SPARKLE
        if (!macUpdater_) {
            macUpdater_=std::make_unique<MacUpdateController>(Configuration::get().updateChannel(),
                [this] { macUpdateExitPrepared_ = prepareApplicationExit(); return macUpdateExitPrepared_; },
                [this] { macUpdateExitPrepared_ = false; cancelApplicationExitPreparation(); }, this);
            if (singleApplication_.isPrimaryInstance() && Configuration::get().versionCheckingEnabled())
                QTimer::singleShot(10000, this, [this] {
                    if (Configuration::get().versionCheckingEnabled()) macUpdater_->checkForUpdates(false);
                });
        }
        if (macUpdater_->available()) return;
#endif
        if (updateService_ || !StorageContext::isInstalled()) return;
#ifdef Q_OS_LINUX
        if (!updateInstallation_) {
            if (updateProbePending_) return;
            updateProbePending_ = true;
            probeCurrentInstallationAsync(this, [this](InstallationIdentity identity) {
                updateProbePending_ = false;
                updateInstallation_ = std::move(identity);
                ensureUpdateService();
                if (pendingUpdateWindow_) {
                    auto window = pendingUpdateWindow_;
                    pendingUpdateWindow_.clear();
                    requestManualUpdate(window);
                }
            });
            return;
        }
#endif
        // 检查与下载必须针对同一个安装身份，只探测一次再分发给两个服务。
        const auto installed=composeInstalledRelease(zzlogg::update::compiledReleaseIdentity(),
            updateInstallation(), currentOsVersion());
        const auto feedConfig=appFeedConfiguration();
        // 本地/Test feed 的状态与缓存走 test 命名空间,不触碰生产状态。
        const bool testFeed=feedConfig.environment==zzlogg::update::TrustEnvironment::Test;
        const auto root=StorageContext::current().runtimePaths().appConfigDirectory;
        const auto path=root.isEmpty() ? QString{} : QDir(root).filePath(
            testFeed ? "updates/test/check-state-v1.json" : "updates/production/check-state-v1.json");
        updateStateStore_=std::make_shared<UpdateStateStore>(path);
        updateService_=std::make_unique<UpdateService>(feedConfig,
            updateStateStore_,installed,
            [] { return QDateTime::currentSecsSinceEpoch(); },this);
        updateService_->setObjectName("applicationUpdateService");
        updateService_->setDisplayVersion(zzlogg::update::parseVersion(QString(kloggVersion()).toStdString()));
        updateDownloadService_=std::make_unique<UpdateDownloadService>(feedConfig,
            installed,updateCachePath(feedConfig.environment),[] { return QDateTime::currentSecsSinceEpoch(); },this);
        updateDownloadService_->setObjectName("applicationUpdateDownloadService");
        connect(updateDownloadService_.get(),&UpdateDownloadService::snapshotChanged,this,[this] {
            if(updateDialog_) { updateDialog_->setDownloadSnapshot(updateDownloadService_->snapshot()); pushUpdateExecutionCapability(); }
        });
        updateService_->setChannel(configuredUpdateChannel());
        updateService_->setAutomaticChecking(singleApplication_.isPrimaryInstance()
            && Configuration::get().versionCheckingEnabled());
        connect(updateService_.get(),&UpdateService::snapshotChanged,this,[this] {
            const auto& snapshot=updateService_->snapshot();
            if (nativeInstallBusy_) return;
            if (snapshot.status==CheckStatus::Checking) {
                updateDownloadService_->invalidate();
                updateDialogDismissed_=false;
            }
            if (updateDialog_) { updateDialog_->setSnapshot(snapshot); pushUpdateExecutionCapability(); }
            if (!snapshot.presentToUser || updateDialogDismissed_ || snapshot.status==CheckStatus::Checking) return;
            if (!updateDialog_ && !mainWindows_.empty())
                showUpdateDialog(mainWindows_.front().second,false);
        });
        connect(this,&QCoreApplication::aboutToQuit,this,[this] {
            updateDialogDismissed_=true;
            if(updateService_) updateService_->cancel();
            if(updateDownloadService_) updateDownloadService_->cancel();
        });
    }

    void showUpdateDialog(QWidget* owner,bool foreground) {
        if (!updateService_) return;
        QWidget* modal=QApplication::activeModalWidget();
        QWidget* parent=modal ? modal : owner;
        if (!updateDialog_) {
            auto* dialog=new UpdateCheckDialog(parent);
            updateDialog_=dialog;
            dialog->setAttribute(Qt::WA_ShowWithoutActivating,!foreground);
            connect(dialog,&UpdateCheckDialog::checkRequested,this,[this] {
                updateDownloadService_->invalidate();
                updateDialogDismissed_=false;
                updateService_->requestCheck(configuredUpdateChannel(),zzlogg::updateqt::CheckOrigin::Manual);
            });
            connect(dialog,&UpdateCheckDialog::cancelRequested,this,[this] { updateService_->cancel(); });
            connect(dialog,&UpdateCheckDialog::downloadRequested,this,[this] {
                updateDownloadService_->requestDownload(updateService_->snapshot());
            });
            connect(dialog,&UpdateCheckDialog::downloadCancelRequested,this,[this] { updateDownloadService_->cancel(); });
            connect(dialog,&UpdateCheckDialog::skipRequested,this,[this] {
                if(updateDownloadService_->snapshot().status==zzlogg::updateqt::DownloadStatus::Downloading) return;
                updateDownloadService_->invalidate();
                updateService_->skipCurrentRelease();
                if (updateDialog_ && !updateService_->snapshot().presentToUser) updateDialog_->close();
            });
            connect(dialog,&UpdateCheckDialog::installRequested,this,[this] {
                installDownloadedUpdate();
            } );
            connect(dialog,&UpdateCheckDialog::installCancelRequested,this,[this] {
#ifdef Q_OS_WIN
                if (portableInstaller_ && portableInstaller_->busy()) {
                    portableInstaller_->cancel();
                    nativeInstallFailed(tr("Update cancelled."), portableInstaller_->logPath());
                    return;
                }
#endif
                if (!nativeInstallBusy_) updateHandoff().cancel();
            });
            connect(dialog,&UpdateCheckDialog::closing,this,[this,dialog] {
                updateDialogDismissed_=true;
                if(updateDialog_==dialog) updateDialog_.clear();
            });
            connect(dialog,&QDialog::finished,dialog,&QObject::deleteLater);
        } else if (foreground && modal && updateDialog_->parentWidget()!=modal) {
            updateDialog_->setParent(modal,Qt::Dialog);
        }
        updateDialog_->setSnapshot(updateService_->snapshot());
        updateDialog_->setDownloadSnapshot(updateDownloadService_->snapshot());
        pushUpdateExecutionCapability();
        updateDialog_->show();
        if (foreground) { updateDialog_->raise(); updateDialog_->activateWindow(); }
    }


    ApplicationUpdateSessionInputs updateSessionInputs() const
    {
        const auto offer = verifiedUpdateOffer();
        ApplicationUpdateSessionInputs inputs;
        inputs.registeredInstallRoot = offer.installRoot;
        inputs.verifiedPackagePath = offer.packagePath;
        inputs.packageSize = offer.packageSize;
        inputs.packageSha256 = offer.packageSha256;
        inputs.releaseIdentityAvailable = zzlogg::update::compiledReleaseIdentity().has_value();
        return inputs;
    }

    ApplicationUpdateHandoff& updateHandoff()
    {
        if ( !updateHandoff_ ) {
            auto handoff = std::make_unique<ApplicationUpdateHandoff>(
                *this, makeUpdateSessionFactory( updateSessionInputs() ) );
            connect( handoff.get(), &ApplicationUpdateHandoff::snapshotChanged, this,
                     [ this ]( const ApplicationUpdateHandoff::Snapshot& snapshot ) {
                         if ( snapshot.state == ApplicationUpdateHandoff::State::Failed ) {
                             LOG_WARNING << "Update handoff failed: "
                                         << static_cast<int>( snapshot.failure ) << " "
                                         << snapshot.detail;
                         }
                         if ( updateDialog_ ) {
                             updateDialog_->setHandoffState( mapHandoffState( snapshot.state ),
                                                             mapHandoffError( snapshot.failure ) );
                         }
                         if ( snapshot.state == ApplicationUpdateHandoff::State::Waiting ) {
                             // Minimal prepared-to-commit interval: the peer is
                             // already live, authenticated and AwaitingAppExit.
                             updateHandoff_->commitExit();
                         }
                     } );
            connect( handoff.get(), &ApplicationUpdateHandoff::exitCommitted, this, [] {
                QCoreApplication::exit( 0 ); // arranged exit, never the restart code
            } );
            updateHandoff_ = std::move( handoff );
        }
        return *updateHandoff_;
    }

    // Capability is presentation only; the dialog clears it on every snapshot
    // change, so it is re-pushed after each delivery.
    void pushUpdateExecutionCapability()
    {
        if ( updateDialog_ ) {
            bool nativeAvailable = false;
            if (updateDownloadService_ && updateDownloadService_->snapshot().status == zzlogg::updateqt::DownloadStatus::Verified
                && updateDownloadService_->snapshot().selection) {
                const auto installation = updateInstallation();
                nativeAvailable = installation.kind == zzlogg::updateqt::InstallationKind::Portable
                    || installation.kind == zzlogg::updateqt::InstallationKind::SystemPackage;
            }
            updateDialog_->setUpdateExecutionAvailable(
                !nativeInstallBusy_ && (nativeAvailable || makeUpdateSessionFactory( updateSessionInputs() ) != nullptr) );
        }
    }

    std::optional<zzlogg::update::Artifact> installationArtifact() const
    {
        using namespace zzlogg::updateqt;
        if (!updateService_ || !updateDownloadService_ || !updateStateStore_) return {};
        const auto& download = updateDownloadService_->snapshot();
        if (download.status != DownloadStatus::Verified || !download.selection) return {};
        const auto current = composeInstalledRelease(zzlogg::update::compiledReleaseIdentity(),
            updateInstallation(), currentOsVersion());
        if (!current) return {};
        const auto channel = updateService_->snapshot().channel;
        const auto state = updateStateStore_->read(channel);
        if (!state.value) return {};
        const auto config = appFeedConfiguration();
        zzlogg::update::VerificationContext context{config.keys, config.environment, config.allowedHosts,
            QDateTime::currentSecsSinceEpoch(), config.buildTime,
            channel == Channel::Stable ? "stable" : "preview", state.value->accepted};
        return zzlogg::update::revalidateUpdateSelection(*download.selection, context, *current).artifact;
    }

    void nativeInstallFailed(const QString& detail, const QString& logPath)
    {
        nativeInstallBusy_ = false;
        cancelApplicationExitPreparation();
        updateGuard_.cancelUpdate();
        LOG_WARNING << "Update installation failed: " << detail << " log: " << logPath;
        if (updateDialog_) {
            updateDialog_->setHandoffState(UpdateCheckDialog::UpdateHandoffState::Failed);
            updateDialog_->setInstallationDetail(detail, logPath);
            pushUpdateExecutionCapability();
        }
    }

    void installDownloadedUpdate()
    {
        using namespace zzlogg::updateqt;
        if (nativeInstallBusy_) return;
#ifdef Q_OS_LINUX
        nativeInstallBusy_ = true;
        if (updateDialog_) updateDialog_->setHandoffState(UpdateCheckDialog::UpdateHandoffState::Installing);
        probeCurrentInstallationAsync(this, [this](InstallationIdentity identity) {
            updateInstallation_ = identity;
            nativeInstallBusy_ = false;
            performDownloadedUpdate(identity);
        });
#else
        performDownloadedUpdate(probeCurrentInstallation());
#endif
    }

    void performDownloadedUpdate(const zzlogg::updateqt::InstallationIdentity& installation)
    {
        using namespace zzlogg::updateqt;
        const auto artifact = installationArtifact();
        if (!artifact) {
            nativeInstallFailed(tr("The update is no longer valid. Check for updates and download again."), {});
            return;
        }
        if (updateDialog_) updateDialog_->setInstallationDetail({});
        if (installation.kind == InstallationKind::Registered) {
            if (updateHandoff_ && !updateHandoff_->isWaiting()) updateHandoff_.reset();
            updateHandoff().begin();
            return;
        }
        if (!prepareApplicationExit()) {
            nativeInstallFailed(tr("Unable to save the current session for restart."), {});
            return;
        }
        const auto packagePath = updateDownloadService_->snapshot().verifiedPath;
#ifdef Q_OS_WIN
        if (installation.kind == InstallationKind::Portable) {
            if (!updateGuard_.reserveUpdate()) {
                nativeInstallFailed(updateGuard_.errorText(), {});
                return;
            }
            if (!portableInstaller_) {
                portableInstaller_ = std::make_unique<PortableUpdateInstaller>(this);
                connect(portableInstaller_.get(), &PortableUpdateInstaller::failed, this, [this](const QString& error) {
                    nativeInstallFailed(error, portableInstaller_->logPath());
                });
                connect(portableInstaller_.get(), &PortableUpdateInstaller::readyToExit, this, [this] {
                    if (!commitApplicationExit()) {
                        portableInstaller_->cancel();
                        nativeInstallFailed(tr("Unable to save the current session for restart."), portableInstaller_->logPath());
                        return;
                    }
                    nativeInstallBusy_ = false;
                    QCoreApplication::exit(0);
                });
            }
            nativeInstallBusy_ = true;
            if (updateDialog_) updateDialog_->setHandoffState(UpdateCheckDialog::UpdateHandoffState::Preparing);
            portableInstaller_->start(packagePath, QByteArray::fromStdString(artifact->sha256),
                qint64(artifact->size), installation.installRoot);
            return;
        }
#elif defined(Q_OS_LINUX)
        if (installation.kind == InstallationKind::SystemPackage) {
            if (!systemInstaller_) {
                systemInstaller_ = std::make_unique<SystemPackageInstaller>(this);
                connect(systemInstaller_.get(), &SystemPackageInstaller::finished, this, [this](bool success, const QString& detail) {
                    if (!success) { nativeInstallFailed(detail, systemInstaller_->logPath()); return; }
                    nativeInstallBusy_ = false;
                    if (!commitApplicationExit()) {
                        nativeInstallFailed(tr("The update was installed. Please close and reopen ZzLogg."), systemInstaller_->logPath());
                        return;
                    }
                    logging::enableFileLogging(false);
                    QCoreApplication::exit(ZzLoggRestartExitCode);
                });
            }
            nativeInstallBusy_ = true;
            if (updateDialog_) updateDialog_->setHandoffState(UpdateCheckDialog::UpdateHandoffState::Installing);
            systemInstaller_->start(packagePath, *artifact);
            return;
        }
#endif
        nativeInstallFailed(tr("Automatic installation is unavailable for this installation."), {});
    }

    static UpdateCheckDialog::UpdateHandoffState mapHandoffState( ApplicationUpdateHandoff::State state )
    {
        using H = ApplicationUpdateHandoff;
        using D = UpdateCheckDialog;
        switch ( state ) {
        case H::State::Idle: return D::UpdateHandoffState::Idle;
        case H::State::Preparing: return D::UpdateHandoffState::Preparing;
        case H::State::Waiting: return D::UpdateHandoffState::Waiting;
        case H::State::ExitCommitted: return D::UpdateHandoffState::ExitCommitted;
        case H::State::Cancelled: return D::UpdateHandoffState::Cancelled;
        case H::State::Failed: return D::UpdateHandoffState::Failed;
        }
        return D::UpdateHandoffState::Idle;
    }

    static UpdateCheckDialog::UpdateHandoffError mapHandoffError( ApplicationUpdateHandoff::Failure failure )
    {
        using H = ApplicationUpdateHandoff;
        using D = UpdateCheckDialog;
        switch ( failure ) {
        case H::Failure::None: return D::UpdateHandoffError::None;
        case H::Failure::ExecutionClosed: return D::UpdateHandoffError::Closed;
        case H::Failure::PreparationFailed: return D::UpdateHandoffError::Preparation;
        case H::Failure::ReservationBlocked: return D::UpdateHandoffError::Blocked;
        case H::Failure::ReservationAbandoned: return D::UpdateHandoffError::Abandoned;
        case H::Failure::ReservationUnavailable: return D::UpdateHandoffError::Unavailable;
        case H::Failure::LaunchFailed:
        case H::Failure::PeerRejected:
        case H::Failure::PeerLost: return D::UpdateHandoffError::Helper;
        case H::Failure::CommitRejected: return D::UpdateHandoffError::Commit;
        case H::Failure::ApprovalDeclined: return D::UpdateHandoffError::ApprovalDeclined;
        // Diagnostic-only: the snapshot state stays Cancelled, so the dialog
        // keeps presenting the ordinary cancelled text.
        case H::Failure::CancellationInProgress: return D::UpdateHandoffError::None;
        }
        return D::UpdateHandoffError::Helper;
    }

    size_t nextWindowIndex() const
    {
        if ( mainWindows_.empty() ) {
            return 0;
        }
        else {
            const auto windowWithMaxIndex = std::max_element(
                mainWindows_.begin(), mainWindows_.end(), []( const auto& lhs, const auto& rhs ) {
                    return lhs.first.windowIndex() < rhs.first.windowIndex();
                } );
            return windowWithMaxIndex->first.windowIndex() + 1;
        }
    }

  private:
    // Directory-scoped instance name: same installation directory (any path
    // casing) forwards, different installation directories stay independent.
    KDSingleApplication singleApplication_{ ApplicationUpdateGuard::singleInstanceName(
        QCoreApplication::applicationDirPath(), QCoreApplication::applicationFilePath() ) };

    MessageReceiver messageReceiver_;

    ApplicationUpdateGuard updateGuard_;

    std::shared_ptr<Session> session_;

    std::list<std::pair<WindowSession, MainWindow*>> mainWindows_;
    QList<QPointer<MainWindow>> ownedWindows_;
    std::stack<QPointer<MainWindow>> activeWindows_;
    MainWindowFactory mainWindowFactory_;

    std::unique_ptr<zzlogg::updateqt::UpdateService> updateService_;
    std::optional<zzlogg::updateqt::InstallationIdentity> updateInstallation_;
    bool updateProbePending_ = false;
    QPointer<QWidget> pendingUpdateWindow_;
    std::shared_ptr<zzlogg::updateqt::UpdateStateStore> updateStateStore_;
    std::unique_ptr<zzlogg::updateqt::SystemPackageInstaller> systemInstaller_;
    bool nativeInstallBusy_ = false;
#ifdef Q_OS_WIN
    std::unique_ptr<PortableUpdateInstaller> portableInstaller_;
#endif
#ifdef ZZLOGG_HAS_SPARKLE
    std::unique_ptr<MacUpdateController> macUpdater_;
    bool macUpdateExitPrepared_ = false;
#endif
    std::unique_ptr<zzlogg::updateqt::UpdateDownloadService> updateDownloadService_;
    QPointer<UpdateCheckDialog> updateDialog_;
    bool updateDialogDismissed_=false;
    bool restartInProgress_ = false;
    enum class ExitPreparationState { Idle, Preparing, Prepared, Cancelling, Committing };
    ExitPreparationState exitPreparationState_ = ExitPreparationState::Idle;
    QList<QPointer<MainWindow>> preparedWindows_;
    bool previousExitRequested_ = false;
    // Destroyed first: a live handoff restores preparation and releases the
    // reservation while every other member is still valid.
    std::unique_ptr<ApplicationUpdateHandoff> updateHandoff_;
};

#endif // KLOGG_KLOGGAPP_H
