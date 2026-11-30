#include <QtTest>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QAction>
#include <QTemporaryDir>
#include "../../testsupport/canonicaltemporarydir.h"
#include <QCheckBox>
#include <ZzFluentUI/ZzInfoBar.h>
#include <QTextBrowser>
#include <QTextBlock>
#include <QTextList>
#include <QScrollBar>
#include <QLocale>
#include <QScopeGuard>
#include <QRegularExpression>
#include <QTranslator>
#include <QDialogButtonBox>
#include <QScreen>
#include <QFontDatabase>
#include <QProgressBar>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <ZzFluentUI/ZzThemeController.h>
#include <ZzFluentUI/ZzFluentStyle.h>
#include "../../update/fixturehelper.h"
#include "../../updateqt/scriptednetwork.h"
#include "zzlogg/updateqt/updateservice.h"
#include "configuration.h"
#include "optionsdialog.h"
#include "mainwindow.h"
#include "storagecontext.h"
#include "recentfiles.h"
#include "savedsearches.h"
#include "updatecheckdialog.h"
using namespace zzlogg::updateqt;
namespace {
zzlogg::update::InstalledRelease installedRelease() {
    zzlogg::update::InstalledRelease result;
    result.version={26,9,0}; result.releaseSequence=1;
    result.osVersion={10,0,22631}; result.dataSchema=1;
    return result;
}
CheckSnapshot availableRelease(nlohmann::json payload=update_fixture::payload()) {
    auto verified=zzlogg::update::verifyManifest(update_fixture::envelope(payload.dump()),update_fixture::context());
    if(!verified.value) qFatal("UI fixture must have a verified release");
    return {CheckStatus::Available,Channel::Stable,verified.value,
        zzlogg::update::selectUpdate(*verified.value,installedRelease()),true,1800000000};
}
}
class UpdateCheckUiTest : public QObject {
    Q_OBJECT
    QTemporaryDir settings_;
private Q_SLOTS:
    void releaseNotesRenderStructureWithoutLoadingResources() {
        QTemporaryDir images;
        QVERIFY(images.isValid());
        QImage image(2,2,QImage::Format_ARGB32);
        image.fill(Qt::red);
        const auto imagePath=images.filePath("private.png");
        QVERIFY(image.save(imagePath));
        const auto imageUrl=QUrl::fromLocalFile(imagePath);
        auto payload=update_fixture::payload();
        payload["notes"]["en"]="## [26.10.00]\n\n### Fixes\n\n- **Startup** is faster\n- Preserve `settings`\n\n"
            "<b>Literal HTML</b>\n\n![remote](https://example.invalid/pixel.png)\n\n";
        payload["notes"]["en"]=payload["notes"]["en"].get<std::string>()
            +"![local]("+imageUrl.toString().toStdString()+")";
        Configuration::get().setLanguage("en");
        UpdateCheckDialog dialog;
        dialog.setSnapshot(availableRelease(payload));
        auto* notes=dialog.findChild<QTextBrowser*>("updateNotes");
        QVERIFY(notes);
        QCOMPARE(notes->document()->firstBlock().text(),QString("Fixes"));
        QVERIFY(dialog.findChild<QLabel*>("updateVersion")->text().contains("26.10.00"));
        QVERIFY(notes->document()->firstBlock().blockFormat().headingLevel()>0);
        QVERIFY(notes->document()->firstBlock().next().textList());
        QVERIFY(notes->toPlainText().contains("<b>Literal HTML</b>"));
        QVERIFY(!notes->openExternalLinks());
        QVERIFY(!notes->openLinks());
        for(const auto& url:{QUrl("https://example.invalid/pixel.png"),imageUrl}) {
            const auto resource=notes->document()->resource(QTextDocument::ImageResource,url);
            QCOMPARE(resource.metaType(),QMetaType::fromType<QImage>());
            QVERIFY(resource.value<QImage>().isNull());
        }
    }
    void verifiedPackageReplacesDownloadWithInstall() {
        UpdateCheckDialog dialog;
        dialog.setSnapshot(availableRelease());
        dialog.setDownloadSnapshot({DownloadStatus::Verified,100,100,{},"cache/package"});
        dialog.setUpdateExecutionAvailable(true);
        QVERIFY(dialog.findChild<QPushButton*>("updateDownload")->isHidden());
        QVERIFY(!dialog.findChild<QPushButton*>("updateInstall")->isHidden());
        QVERIFY(dialog.findChild<QPushButton*>("updateInstall")->isEnabled());
    }
    void checkFailureOffersWorkingRetryAndCloseActions() {
        UpdateCheckDialog dialog;
        dialog.setSnapshot({CheckStatus::NetworkError,Channel::Stable,{},{},true});
        dialog.show();
        auto* retry=dialog.findChild<QPushButton*>("updateCheck");
        QVERIFY(retry->isVisible() && retry->isEnabled());
        QSignalSpy requested(&dialog,&UpdateCheckDialog::checkRequested);
        retry->click();
        QCOMPARE(requested.count(),1);
        auto* close=dialog.findChild<QPushButton*>("updateLater");
        QVERIFY(close->isVisible() && close->isEnabled());
        close->click();
        QVERIFY(!dialog.isVisible());
    }
    void initTestCase() {
        QVERIFY(StorageContext::install({StorageMode::CustomDirectory,settings_.path(),settings_.filePath("storage.ini"),true}));
        Configuration::getSynced();
        RecentFiles::getSynced(); SavedSearches::getSynced();
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/consola.ttf");
        QStandardPaths::setTestModeEnabled(true);
    }
    void updateHintsReflectActualCapability() {
        UpdateCheckDialog dialog;
        auto* hint = dialog.findChild<QLabel*>("updateHint");
        QVERIFY(hint);
        dialog.setSnapshot({CheckStatus::NotConfigured, Channel::Stable, {}, {}, true});
        QVERIFY(hint->text().contains("online update service"));
        dialog.setSnapshot({CheckStatus::ReleaseInformation, Channel::Preview, {}, {}, true});
        QVERIFY(hint->text().contains("this installation"));
        dialog.setSnapshot(availableRelease());
        dialog.setDownloadSnapshot({DownloadStatus::Verified, 100, 100, {}, "cache/package"});
        QVERIFY(hint->text().isEmpty());
        QVERIFY(hint->isHidden());
        dialog.setUpdateExecutionAvailable(true);
        QVERIFY(!hint->text().contains("not available"));
        QVERIFY(hint->text().contains("install"));
        dialog.setHandoffState(UpdateCheckDialog::UpdateHandoffState::Waiting);
        QVERIFY(!dialog.findChild<QPushButton*>("updateSkip")->isEnabled());
    }
    void upToDateNeverMentionsInstallCapability() {
        UpdateCheckDialog dialog;
        auto* hint=dialog.findChild<QLabel*>("updateHint");
        QVERIFY(hint);
        dialog.setSnapshot({CheckStatus::UpToDate,Channel::Stable,{},{},true});
        // Mentioning install capability here reads as "a new version exists but cannot be installed".
        QVERIFY(hint->text().isEmpty());
        // The service retains the verified manifest even when it finds no update.
        auto current=availableRelease();
        current.status=CheckStatus::UpToDate;
        current.decision->status=zzlogg::update::DecisionStatus::NoUpdate;
        dialog.setSnapshot(current);
        QVERIFY(dialog.findChild<QTextBrowser*>("updateNotes")->isHidden());
        QVERIFY(dialog.findChild<QPushButton*>("updateSkip")->isHidden());
        QVERIFY(!dialog.findChild<QLabel*>("updateVersion")->text().contains(QChar(0x2192)));
        dialog.setSnapshot({CheckStatus::Idle,Channel::Stable,{},{},true});
        QVERIFY(hint->text().isEmpty());
    }
    void notConfiguredIsNotUpToDate() {
        UpdateCheckDialog dialog;
        dialog.setSnapshot({CheckStatus::NotConfigured,Channel::Stable,{},{},true});
        auto* status=dialog.findChild<QLabel*>("updateStatus");
        QVERIFY(status);
        QCOMPARE(status->text(),QString("Update service is not configured."));
        QVERIFY(!dialog.isModal());
    }
    // A missing download action or offering unsigned/informational packages breaks this contract.
    void downloadRequiresAvailableSelectedRelease() {
        UpdateCheckDialog dialog;
        auto* download=dialog.findChild<QPushButton*>("updateDownload");
        QVERIFY(download);
        auto snapshot=availableRelease();
        dialog.setSnapshot(snapshot);
        QVERIFY(!download->isHidden()); QVERIFY(download->isEnabled());
        QSignalSpy requested(&dialog,SIGNAL(downloadRequested()));
        QVERIFY(requested.isValid()); download->click(); QCOMPARE(requested.count(),1);
        for(auto status:{CheckStatus::NotConfigured,CheckStatus::ReleaseInformation,CheckStatus::Unsupported}) {
            snapshot.status=status; dialog.setSnapshot(snapshot);
            QVERIFY(download->isHidden()); QVERIFY(!download->isEnabled());
        }
        snapshot=availableRelease(); snapshot.decision.reset(); dialog.setSnapshot(snapshot);
        QVERIFY(download->isHidden()); QVERIFY(!download->isEnabled());
        snapshot=availableRelease(); snapshot.release.reset(); dialog.setSnapshot(snapshot);
        QVERIFY(download->isHidden()); QVERIFY(!download->isEnabled());
    }
    // Progress must not overflow and active downloads must block skip/duplicate actions.
    void downloadProgressAndRetryStates() {
        const auto locale=QLocale();
        const auto restoreLocale=qScopeGuard([&] { QLocale::setDefault(locale); });
        QLocale::setDefault(QLocale::c());
        UpdateCheckDialog dialog; dialog.setSnapshot(availableRelease());
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,12'500'000,80'000'000});
        auto* progress=dialog.findChild<QProgressBar*>("updateDownloadProgress");
        QVERIFY(progress); QCOMPARE(progress->value(),15);
        auto* download=dialog.findChild<QPushButton*>("updateDownload");
        QVERIFY(!download->isEnabled());
        QVERIFY(!dialog.findChild<QPushButton*>("updateSkip")->isEnabled());
        auto* status=dialog.findChild<QLabel*>("updateDownloadStatus");
        QVERIFY(status->text().contains("12.50 / 80.00 MB · 15.63% · 0.00 MB/s"));
        QSignalSpy cancelled(&dialog,&UpdateCheckDialog::downloadCancelRequested);
        dialog.findChild<QPushButton*>("updateCancel")->click(); QCOMPARE(cancelled.count(),1);
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,3'000'000'000,4'000'000'000});
        QCOMPARE(progress->value(),75); QVERIFY(status->text().contains("3000.00 / 4000.00 MB · 75.00%"));
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,0,0}); QCOMPARE(progress->maximum(),0);
        QVERIFY(status->text().contains("0.00 MB received · 0.00 MB/s"));
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,25,100});
        QVERIFY(status->text().contains("0.00 / 0.00 MB · 25.00%"));
        for(auto terminal:{DownloadStatus::Failed,DownloadStatus::Cancelled}) {
            dialog.setDownloadSnapshot({terminal,0,0,DownloadError::Network});
            QVERIFY(download->isEnabled()); QVERIFY(!dialog.findChild<QPushButton*>("updateCancel")->isEnabled());
            QCOMPARE(download->text(),QString("Retry download"));
        }
        dialog.setDownloadSnapshot({DownloadStatus::Verified,100,100,{},"cache/package"});
        QCOMPARE(progress->value(),100); QVERIFY(!download->isEnabled());
        QCOMPARE(status->text(),QString("Download verified.\n0.00 / 0.00 MB · 100.00%"));
        dialog.setDownloadSnapshot({DownloadStatus::Unavailable}); QVERIFY(!download->isEnabled());
    }
    void downloadSpeedTracksRecentBytesAndResets() {
        const auto locale=QLocale();
        const auto restoreLocale=qScopeGuard([&] { QLocale::setDefault(locale); });
        QLocale::setDefault(QLocale::c());
        UpdateCheckDialog dialog; dialog.setSnapshot(availableRelease());
        auto* status=dialog.findChild<QLabel*>("updateDownloadStatus");
        QVERIFY(status);
        const auto speed=[&] {
            const auto match=QRegularExpression("([0-9]+\\.[0-9]{2}) MB/s$").match(status->text());
            return match.hasMatch() ? match.captured(1).toDouble() : -1.0;
        };
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,0,10'000'000});
        QCOMPARE(speed(),0.0);
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,1'000'000,10'000'000});
        QTRY_VERIFY_WITH_TIMEOUT(speed()>0.0,10000);
        QVERIFY(speed()<10.0); // About 1 MB/s, not bytes/s or MB/ms.
        // No further network callbacks: the timer must clear stale speed.
        QTRY_COMPARE_WITH_TIMEOUT(speed(),0.0,10000);
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,2'000'000,10'000'000});
        QTRY_VERIFY_WITH_TIMEOUT(speed()>0.0,10000);
        dialog.setDownloadSnapshot({DownloadStatus::Cancelled});
        QVERIFY(!status->text().contains("MB/s"));
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,0,10'000'000});
        QCOMPARE(speed(),0.0);
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,1'000'000,10'000'000});
        QTRY_VERIFY_WITH_TIMEOUT(speed()>0.0,10000);
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,0,10'000'000});
        QCOMPARE(speed(),0.0);
        dialog.setDownloadSnapshot({DownloadStatus::Verified,10'000'000,10'000'000});
        QVERIFY(!status->text().contains("MB/s"));
        QVERIFY(status->text().contains("10.00 / 10.00 MB · 100.00%"));
    }
    void downloadMegabytesAreTranslated() {
        const auto locale=QLocale();
        const auto restoreLocale=qScopeGuard([&] { QLocale::setDefault(locale); });
        QLocale::setDefault(QLocale::c());
        const QStringList languages{"en","zh_CN","zh_TW"};
        const QStringList received{"1.25 MB received","已下载 1.25 MB","已下載 1.25 MB"};
        for(int i=0;i<languages.size();++i) {
            QTranslator translator;
            QVERIFY(translator.load(QString(ZZLOGG_UI_QM_DIR)+"/"+languages[i]+".qm"));
            qApp->installTranslator(&translator);
            UpdateCheckDialog dialog; dialog.setSnapshot(availableRelease());
            dialog.setDownloadSnapshot({DownloadStatus::Downloading,1'250'000,0});
            const auto text=dialog.findChild<QLabel*>("updateDownloadStatus")->text();
            QVERIFY2(text.contains(received[i]+" · 0.00 MB/s"),qPrintable(text));
            qApp->removeTranslator(&translator);
        }
    }
    // Network progress must preserve the user's place/selection in the release notes.
    void progressPreservesReleaseNotesSelection() {
        auto payload=update_fixture::payload();
        payload["notes"]["en"]=(QString("### Test update\n\n")
            +QString("- Preserve **reader position** while downloading.\n").repeated(120)).toStdString();
        Configuration::get().setLanguage("en");
        UpdateCheckDialog dialog; dialog.setSnapshot(availableRelease(payload));
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,25'000'000,100'000'000});
        dialog.show();
        QCoreApplication::processEvents();
        auto* notes=dialog.findChild<QTextBrowser*>("updateNotes");
        QCOMPARE(notes->verticalScrollBar()->value(),0);
        auto cursor=notes->textCursor(); cursor.setPosition(0);
        cursor.setPosition(4,QTextCursor::KeepAnchor); notes->setTextCursor(cursor);
        QCOMPARE(notes->textCursor().selectedText(),QString("Test"));
        QVERIFY(notes->verticalScrollBar()->maximum()>0);
        notes->verticalScrollBar()->setValue(notes->verticalScrollBar()->maximum()/2);
        const auto position=notes->verticalScrollBar()->value();
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,35'000'000,100'000'000});
        QCoreApplication::processEvents();
        auto* status=dialog.findChild<QLabel*>("updateDownloadStatus");
        QTRY_VERIFY_WITH_TIMEOUT(!status->text().endsWith(" · 0.00 MB/s"),10000);
        QCOMPARE(notes->textCursor().selectedText(),QString("Test"));
        QCOMPARE(notes->verticalScrollBar()->value(),position);
    }
    // Real service callbacks after close or parent destruction must never reach the retired dialog.
    void closingDownloadCancelsBeforeLateReply() {
        const auto context=update_fixture::context();
        FeedConfiguration config{"https://updates.example.invalid/stable","https://updates.example.invalid/preview",
            context.keys,context.allowedHosts,context.buildTime,context.environment};
        for(bool destroyParent:{false,true}) {
            CanonicalTemporaryDir cache; auto* network=new ScriptedNetworkManager;
            NetworkScript hanging; hanging.hang=true; network->scripts.push_back(hanging);
            UpdateDownloadService service(config,installedRelease(),cache.path(),[]{return 1800000000;},nullptr,[&]{return network;});
            auto* parent=new QWidget;
            QPointer<UpdateCheckDialog> dialog=new UpdateCheckDialog(parent);
            dialog->setSnapshot(availableRelease());
            int deliveries=0;
            connect(&service,&UpdateDownloadService::snapshotChanged,this,[&] {
                if(dialog) { ++deliveries; dialog->setDownloadSnapshot(service.snapshot()); }
            });
            connect(dialog,&UpdateCheckDialog::downloadRequested,&service,[&]{service.requestDownload(availableRelease());});
            connect(dialog,&UpdateCheckDialog::closing,this,[&]{dialog.clear();});
            connect(dialog,&UpdateCheckDialog::downloadCancelRequested,&service,&UpdateDownloadService::cancel);
            dialog->findChild<QPushButton*>("updateDownload")->click();
            QCOMPARE(service.snapshot().status,DownloadStatus::Downloading); QCOMPARE(deliveries,1);
            QSignalSpy changed(&service,&UpdateDownloadService::snapshotChanged);
            if(destroyParent) delete parent; else { dialog->show(); dialog->close(); }
            QVERIFY(!dialog); QCOMPARE(service.snapshot().status,DownloadStatus::Cancelled);
            QCoreApplication::processEvents(); QCOMPARE(changed.count(),1); QCOMPARE(deliveries,1);
            if(!destroyParent) delete parent;
        }
    }
    // Retry must use the saved signed release, recheck expiry, and only show verified bytes on success.
    void realDownloadRetryRevalidatesSavedRelease() {
        const auto context=update_fixture::context();
        FeedConfiguration config{"https://updates.example.invalid/stable","https://updates.example.invalid/preview",
            context.keys,context.allowedHosts,context.buildTime,context.environment};
        auto payload=update_fixture::payload(); payload["artifacts"][0]["size"]="7";
        payload["artifacts"][0]["sha256"]=QCryptographicHash::hash("package",QCryptographicHash::Sha256).toHex().toStdString();
        const auto saved=availableRelease(payload);
        for(bool expire:{false,true}) {
            CanonicalTemporaryDir cache; qint64 now=1800000000;
            auto* network=new ScriptedNetworkManager;
            NetworkScript fail; fail.status=503;
            NetworkScript good; good.body="package"; network->scripts={fail,good};
            UpdateDownloadService service(config,installedRelease(),cache.path(),[&]{return now;},nullptr,[&]{return network;});
            UpdateCheckDialog dialog; dialog.setSnapshot(saved);
            connect(&dialog,&UpdateCheckDialog::downloadRequested,&service,[&]{service.requestDownload(saved);});
            connect(&service,&UpdateDownloadService::snapshotChanged,&dialog,[&]{dialog.setDownloadSnapshot(service.snapshot());});
            auto* download=dialog.findChild<QPushButton*>("updateDownload");
            QCOMPARE(service.snapshot().status,DownloadStatus::Idle); QVERIFY(network->requests.isEmpty());
            download->click(); QTRY_COMPARE(service.snapshot().status,DownloadStatus::Failed);
            QVERIFY(download->isEnabled());
            if(expire) now=1800003600;
            download->click();
            QTRY_COMPARE(service.snapshot().status,expire ? DownloadStatus::Unavailable : DownloadStatus::Verified);
            QCOMPARE(network->requests.size(),expire ? 1 : 2);
            if(expire) QVERIFY(service.snapshot().verifiedPath.isEmpty());
            else {
                QFile file(service.snapshot().verifiedPath); QVERIFY(file.open(QIODevice::ReadOnly));
                QCOMPARE(file.readAll(),QByteArray("package"));
                QCOMPARE(dialog.findChild<QProgressBar*>("updateDownloadProgress")->value(),100);
            }
        }
    }
    void closingManualCheckCancelsOnce() {
        UpdateCheckDialog dialog;
        QSignalSpy cancelled(&dialog,&UpdateCheckDialog::cancelRequested);
        dialog.setSnapshot({CheckStatus::Checking,Channel::Stable,{},{},true});
        dialog.show();
        dialog.close();
        QCOMPARE(cancelled.count(),1);
    }
    void destroyingParentCancelsManualCheck() {
        auto* parent=new QWidget;
        auto* dialog=new UpdateCheckDialog(parent);
        QSignalSpy cancelled(dialog,&UpdateCheckDialog::cancelRequested);
        dialog->setSnapshot({CheckStatus::Checking,Channel::Stable,{},{},true});
        delete parent;
        QCOMPARE(cancelled.count(),1);
    }
    void checkingShowsCancelWhileActive() {
        UpdateCheckDialog dialog;
        dialog.setSnapshot({CheckStatus::Checking,Channel::Stable,{},{},true});
        dialog.show();
        QCoreApplication::processEvents();
        auto* cancel=dialog.findChild<QPushButton*>("updateCancel");
        QVERIFY(cancel);
        QVERIFY(cancel->isVisible());
        QVERIFY(cancel->isEnabled());
        QVERIFY(dialog.findChild<QPushButton*>("updateCheck")->isHidden());
    }
    void parentDestructionCancelsServiceBeforeLateReply() {
        QTemporaryDir directory;
        auto store=std::make_shared<UpdateStateStore>(directory.filePath("state.json"));
        const auto context=update_fixture::context();
        FeedConfiguration config{"https://updates.example.invalid/stable",
            "https://updates.example.invalid/preview",context.keys,context.allowedHosts,
            context.buildTime,context.environment};
        auto* network=new ScriptedNetworkManager;
        NetworkScript script; script.hang=true; network->scripts.push_back(script);
        UpdateService service(config,store,{},[]{return 1800000000;},nullptr,[&]{return network;});
        auto* parent=new QWidget;
        QPointer<UpdateCheckDialog> dialog=new UpdateCheckDialog(parent);
        bool dismissed=false;
        connect(dialog,&UpdateCheckDialog::closing,this,[&]{dismissed=true; dialog.clear();});
        connect(dialog,&UpdateCheckDialog::cancelRequested,&service,&UpdateService::cancel);
        connect(&service,&UpdateService::snapshotChanged,this,[&]{
            if(dialog) dialog->setSnapshot(service.snapshot());
        });
        service.requestCheck(Channel::Stable,CheckOrigin::Manual);
        QCOMPARE(service.snapshot().status,CheckStatus::Checking);
        QCOMPARE(network->requests.size(),1);
        QSignalSpy changed(&service,&UpdateService::snapshotChanged);
        delete parent;
        QVERIFY(dismissed); QVERIFY(!dialog);
        QCOMPARE(service.snapshot().status,CheckStatus::Cancelled);
        QCOMPARE(changed.count(),1);
        QCoreApplication::processEvents();
        QCOMPARE(changed.count(),1);
        QVERIFY(!store->read(Channel::Stable).value->accepted);
    }
    void settingsHasIndependentChannelPage() {
        try {
        OptionsDialog dialog;
        auto* channel=dialog.findChild<QComboBox*>("updateChannel");
        QVERIFY(channel); QCOMPARE(channel->count(),2);
        QVERIFY(dialog.findChild<QPushButton*>("updateCheckNow"));
        } catch(const std::exception& error) { QFAIL(error.what()); }
    }
    void menuOffersCheckAction() {
        MainWindow window{WindowSession{std::make_shared<Session>(),"update-ui",0}};
        auto* action=window.findChild<QAction*>("checkUpdatesAction");
        QVERIFY(action);
        QSignalSpy requested(&window,SIGNAL(checkUpdatesRequested()));
        action->trigger(); QCOMPARE(requested.count(),1);
    }
    void displayChangesDoNotInventCheckTime() {
        UpdateCheckDialog dialog;
        CheckSnapshot snapshot{CheckStatus::UpToDate,Channel::Stable,{},{},true};
        snapshot.checkedAt=1800000000;
        dialog.setSnapshot(snapshot);
        auto* details=dialog.findChild<QLabel*>("updateDetails");
        QVERIFY(details->text().contains(QLocale().toString(QDateTime::fromSecsSinceEpoch(1800000000).toLocalTime(),QLocale::ShortFormat)));
        const auto text=details->text(); snapshot.presentToUser=false; dialog.setSnapshot(snapshot);
        QCOMPARE(details->text(),text);
        dialog.setSnapshot({CheckStatus::Idle,Channel::Preview});
        QVERIFY(details->text().isEmpty());
    }
    void applyCancelAndImmediateCheckRespectSavedChannel() {
        auto& config=Configuration::get();
        config.setUpdateChannel("stable"); config.setVersionCheckingEnabled(true); config.save();
        {
            OptionsDialog dialog;
            auto* channel=dialog.findChild<QComboBox*>("updateChannel");
            auto* automatic=dialog.findChild<QCheckBox*>("updateAutomatic");
            QVERIFY(channel && automatic);
            channel->setCurrentIndex(1); automatic->setChecked(false);
            QSignalSpy requested(&dialog,SIGNAL(checkUpdatesRequested()));
            dialog.findChild<QPushButton*>("updateCheckNow")->click();
            QCOMPARE(requested.count(),1); QCOMPARE(config.updateChannel(),QString("stable"));
            QVERIFY(config.versionCheckingEnabled());
            dialog.reject();
        }
        QCOMPARE(config.updateChannel(),QString("stable")); QVERIFY(config.versionCheckingEnabled());
        OptionsDialog dialog;
        dialog.findChild<QComboBox*>("updateChannel")->setCurrentIndex(1);
        dialog.findChild<QCheckBox*>("updateAutomatic")->setChecked(false);
        config.setLanguage(dialog.findChild<QComboBox*>("languageComboBox")->currentData().toString());
        dialog.buttonBox->button(QDialogButtonBox::Apply)->click();
        QCOMPARE(Configuration::getSynced().updateChannel(),QString("preview"));
        QVERIFY(!Configuration::get().versionCheckingEnabled());
        QVERIFY(dialog.findChild<QLabel*>("updateAppliedChannel")->text().contains("Preview"));
    }
    void notesKeepHtmlLiteralAndLanguageSwitchesLive() {
        auto payload=update_fixture::payload();
        payload["notes"]["en"]="<b>Not HTML</b> https://example.invalid";
        payload["notes"]["zh_CN"]="简体说明";
        payload["notes"]["zh_TW"]="繁體說明";
        auto verified=zzlogg::update::verifyManifest(update_fixture::envelope(payload.dump()),update_fixture::context());
        QVERIFY(verified.value);
        UpdateCheckDialog dialog;
        dialog.setSnapshot({CheckStatus::ReleaseInformation,Channel::Stable,verified.value,{},true});
        auto* notes=dialog.findChild<QTextBrowser*>("updateNotes"); QVERIFY(notes);
        const QStringList languages{"en","zh_CN","zh_TW"};
        const QStringList expected{"<b>Not HTML</b> https://example.invalid","简体说明","繁體說明"};
        const QStringList titles{"Check for updates","检查更新","檢查更新"};
        const QStringList downloadLabels{"Download update","下载更新","下載更新"};
        const QStringList verifiedLabels{"Download verified.",
            "下载已验证。","下載已驗證。"};
        for(int i=0;i<3;++i) {
            QTranslator translator;
            QVERIFY(translator.load(QString(ZZLOGG_UI_QM_DIR)+"/"+languages[i]+".qm"));
            Configuration::get().setLanguage(languages[i]);
            qApp->installTranslator(&translator); QCoreApplication::processEvents();
            QCOMPARE(notes->toPlainText(),expected[i]); QCOMPARE(dialog.windowTitle(),titles[i]);
            dialog.setDownloadSnapshot({DownloadStatus::Downloading,25,100});
            QCOMPARE(dialog.findChild<QPushButton*>("updateDownload")->text(),downloadLabels[i]);
            dialog.setDownloadSnapshot({DownloadStatus::Verified,100,100});
            QVERIFY(dialog.findChild<QLabel*>("updateDownloadStatus")->text().startsWith(verifiedLabels[i]));
            qApp->removeTranslator(&translator);
        }
    }
    // The quit-and-install action requires both the execution capability and a
    // fresh selected verified package; every check/selection/download change
    // clears the pushed capability and the default production state hides it.
    void installActionRequiresCapabilityAndFreshVerifiedPackage() {
        UpdateCheckDialog dialog;
        auto* install=dialog.findChild<QPushButton*>("updateInstall");
        QVERIFY(install);
        QVERIFY(install->isHidden()); QVERIFY(!install->isEnabled());
        QSignalSpy requested(&dialog,SIGNAL(installRequested()));
        QVERIFY(requested.isValid());
        dialog.setSnapshot(availableRelease());
        dialog.setDownloadSnapshot({DownloadStatus::Verified,100,100,{},"cache/package"});
        QVERIFY(install->isHidden()); QVERIFY(!install->isEnabled());
        dialog.setUpdateExecutionAvailable(true);
        QVERIFY(!install->isHidden()); QVERIFY(install->isEnabled());
        QCOMPARE(install->text(),QString("Quit and install update"));
        install->click(); QCOMPARE(requested.count(),1);
        auto checking=availableRelease(); checking.status=CheckStatus::Checking;
        dialog.setSnapshot(checking);
        QVERIFY(install->isHidden()); QVERIFY(!install->isEnabled());
        dialog.setSnapshot(availableRelease());
        QVERIFY(install->isHidden()); // capability stayed cleared
        dialog.setUpdateExecutionAvailable(true);
        QVERIFY(!install->isHidden()); QVERIFY(install->isEnabled());
        dialog.setDownloadSnapshot({DownloadStatus::Downloading,25,100});
        QVERIFY(install->isHidden()); QVERIFY(!install->isEnabled());
        dialog.setUpdateExecutionAvailable(true);
        QVERIFY(install->isHidden()); // no verified package while downloading
        auto info=availableRelease(); info.status=CheckStatus::ReleaseInformation;
        dialog.setSnapshot(info);
        dialog.setDownloadSnapshot({DownloadStatus::Verified,100,100,{},"cache/package"});
        dialog.setUpdateExecutionAvailable(true);
        QVERIFY(install->isHidden()); QVERIFY(!install->isEnabled());
        QCOMPARE(requested.count(),1);
    }
    // Preparing/waiting disable selection changes; close and ESC both cancel.
    void handoffStatesDisableSelectionChangesAndCloseCancels() {
        using S=UpdateCheckDialog::UpdateHandoffState;
        UpdateCheckDialog dialog;
        dialog.setSnapshot(availableRelease());
        dialog.setDownloadSnapshot({DownloadStatus::Verified,100,100,{},"cache/package"});
        dialog.setUpdateExecutionAvailable(true);
        auto* install=dialog.findChild<QPushButton*>("updateInstall");
        auto* download=dialog.findChild<QPushButton*>("updateDownload");
        auto* skip=dialog.findChild<QPushButton*>("updateSkip");
        auto* later=dialog.findChild<QPushButton*>("updateLater");
        auto* cancel=dialog.findChild<QPushButton*>("updateCancel");
        auto* status=dialog.findChild<ZzFluentUI::ZzInfoBar*>("updateNotice");
        QVERIFY(status);
        dialog.show();
        dialog.setHandoffState(S::Preparing);
        QVERIFY(!download->isEnabled());
        QVERIFY(!skip->isEnabled()); QVERIFY(!later->isEnabled());
        QVERIFY(!install->isEnabled()); QVERIFY(!install->isHidden());
        QVERIFY(cancel->isEnabled()); QVERIFY(!cancel->isHidden());
        QCOMPARE(cancel->text(),QString("Cancel update"));
        QCOMPARE(status->message(),QString("Preparing the update. Waiting for the installer to be ready..."));
        QSignalSpy cancelledSpy(&dialog,SIGNAL(installCancelRequested()));
        QVERIFY(cancelledSpy.isValid());
        QTest::keyClick(&dialog,Qt::Key_Escape);
        QCOMPARE(cancelledSpy.count(),1);
        QVERIFY(dialog.isVisible());
        dialog.setHandoffState(S::Waiting);
        QCOMPARE(status->message(),QString("Closing ZzLogg and starting the update..."));
        cancel->click(); QCOMPARE(cancelledSpy.count(),2);
        QVERIFY(dialog.isVisible());
        dialog.setHandoffState(S::Cancelled);
        QVERIFY(install->isEnabled());
        QCOMPARE(status->message(),QString("Update cancelled. Your session is unchanged."));
        dialog.close();
        QVERIFY(!dialog.isVisible());
    }

    void systemInstallationCannotBeInterruptedByClosingDialog() {
        UpdateCheckDialog dialog;
        dialog.setHandoffState(UpdateCheckDialog::UpdateHandoffState::Installing);
        dialog.show();
        QVERIFY(!dialog.findChild<QPushButton*>("updateCancel")->isEnabled());
        QVERIFY(!dialog.findChild<QPushButton*>("updateInstall")->isEnabled());
        QSignalSpy closing(&dialog, &UpdateCheckDialog::closing);
        QTest::keyClick(&dialog, Qt::Key_Escape);
        QCOMPARE(closing.count(), 0);
        QVERIFY(dialog.isVisible());
    }
    // Failure texts are the controller-to-UI error mapping, never raw detail.
    void handoffFailureStatesShowMappedTexts() {
        using E=UpdateCheckDialog::UpdateHandoffError;
        using S=UpdateCheckDialog::UpdateHandoffState;
        UpdateCheckDialog dialog;
        dialog.setSnapshot(availableRelease());
        auto* status=dialog.findChild<ZzFluentUI::ZzInfoBar*>("updateNotice");
        QVERIFY(status);
        const QList<QPair<E,QString>> cases{
            {E::Preparation,QString("Unable to prepare the update. Your session is unchanged.")},
            {E::Blocked,QString("The installation directory is in use. Close other ZzLogg instances and any File Explorer or terminal windows using this directory, then try again.")},
            {E::Abandoned,QString("A previous update did not finish cleanly. Wait a moment and try again.")},
            {E::Unavailable,QString("The installation directory could not be verified. The update was not started.")},
            {E::Helper,QString("The update helper could not be started. Your session is unchanged.")},
            {E::Commit,QString("The update could not be committed. Your session is unchanged.")},
            {E::ApprovalDeclined,QString("Administrator approval was declined. No changes were made.")},
            {E::Closed,QString("Updates are not available for this installation.")},
        };
        for(const auto& entry:cases) {
            dialog.setHandoffState(S::Failed,entry.first);
            QCOMPARE(status->message(),entry.second);
            QVERIFY(!status->isHidden());
            dialog.setHandoffState(S::Idle);
            QVERIFY(status->message().isEmpty());
            QVERIFY(status->isHidden());
        }
    }
    // Handoff strings switch live between English, simplified and traditional.
    void handoffStringsTranslateLive() {
        using E=UpdateCheckDialog::UpdateHandoffError;
        using S=UpdateCheckDialog::UpdateHandoffState;
        UpdateCheckDialog dialog;
        dialog.setSnapshot(availableRelease());
        auto* install=dialog.findChild<QPushButton*>("updateInstall");
        auto* status=dialog.findChild<ZzFluentUI::ZzInfoBar*>("updateNotice");
        const QStringList languages{"en","zh_CN","zh_TW"};
        const QStringList installLabels{"Quit and install update","退出并安装更新","結束並安裝更新"};
        const QStringList preparingTexts{"Preparing the update. Waiting for the installer to be ready...",
            "正在准备更新，等待安装程序就绪...","正在準備更新，等待安裝程式就緒..."};
        const QStringList cancelledTexts{"Update cancelled. Your session is unchanged.",
            "更新已取消，会话未更改。","更新已取消，工作階段未變更。"};
        const QStringList abandonedTexts{"A previous update did not finish cleanly. Wait a moment and try again.",
            "上一次更新未正常完成。请稍候再试。","上一次更新未正常完成。請稍候再試。"};
        for(int i=0;i<3;++i) {
            QTranslator translator;
            QVERIFY(translator.load(QString(ZZLOGG_UI_QM_DIR)+"/"+languages[i]+".qm"));
            Configuration::get().setLanguage(languages[i]);
            qApp->installTranslator(&translator); QCoreApplication::processEvents();
            dialog.setDownloadSnapshot({DownloadStatus::Verified,100,100,{},"cache/package"});
            dialog.setUpdateExecutionAvailable(true);
            QCOMPARE(install->text(),installLabels[i]);
            dialog.setHandoffState(S::Preparing);
            QCOMPARE(status->message(),preparingTexts[i]);
            dialog.setHandoffState(S::Cancelled);
            QCOMPARE(status->message(),cancelledTexts[i]);
            dialog.setHandoffState(S::Failed,E::Abandoned);
            QCOMPARE(status->message(),abandonedTexts[i]);
            dialog.setHandoffState(S::Idle);
            qApp->removeTranslator(&translator);
        }
    }
    void capturesReadableUpdateStates() {
        auto payload=update_fixture::payload();
        payload["version"]="26.11.05";
        payload["artifacts"][0]["size"]="80000000";
        payload["notes"]["en"]="### Fixes\n\n- Keep administrator privileges when restarting after an update.\n"
            "- Restore syntax highlighting beyond **100,000 lines**.\n\n### Interface\n\n"
            "- Choose an accent color in Preferences.\n- Remove the scratchpad and its shortcuts.\n";
        payload["notes"]["zh_CN"]="### 修复\n\n- 更新后自动重启，保留原有管理员权限。\n"
            "- 修复超过 **10 万行**后语法高亮消失的问题。\n\n### 界面调整\n\n"
            "- 在首选项中自定义强调色，切换主题后保留。\n- 移除暂存器及相关菜单和快捷键。\n";
        payload["notes"]["zh_TW"]="### 修復\n\n- 更新後自動重新啟動，保留原有管理員權限。\n"
            "- 修復超過 **10 萬行**後語法醒目提示消失的問題。\n\n### 介面調整\n\n"
            "- 在偏好設定中自訂強調色，切換佈景主題後保留。\n- 移除便條及相關選單與快捷鍵。\n";
        auto* theme=new ZzFluentUI::ZzThemeController(qApp);
        qApp->setStyle(new ZzFluentUI::ZzFluentStyle(theme));
        for(const auto* language:{"en","zh_CN","zh_TW"}) {
            QTranslator translator;
            QVERIFY(translator.load(QString(ZZLOGG_UI_QM_DIR)+"/"+language+".qm"));
            Configuration::get().setLanguage(language);
            qApp->installTranslator(&translator);
            for(auto mode:{ZzFluentUI::ZzThemeMode::Light,ZzFluentUI::ZzThemeMode::Dark}) {
                theme->setMode(mode);
                for(const QString& state:{QStringLiteral("available"),QStringLiteral("downloading"),
                    QStringLiteral("verified"),QStringLiteral("checking"),QStringLiteral("latest"),QStringLiteral("error")}) {
                    UpdateCheckDialog dialog;
                    if(state=="checking") dialog.setSnapshot({CheckStatus::Checking,Channel::Stable,{},{},true});
                    else if(state=="latest") dialog.setSnapshot({CheckStatus::UpToDate,Channel::Stable,{},{},true});
                    else if(state=="error") dialog.setSnapshot({CheckStatus::NetworkError,Channel::Stable,{},{},true});
                    else {
                        auto snapshot=availableRelease(payload);
                        snapshot.checkedAt=QDateTime(QDate(2026,11,30),QTime(15,30)).toSecsSinceEpoch();
                        dialog.setSnapshot(snapshot);
                        if(state=="downloading") dialog.setDownloadSnapshot({DownloadStatus::Downloading,32500000,80000000});
                        if(state=="verified") dialog.setDownloadSnapshot({DownloadStatus::Verified,80000000,80000000,{},"cache/package"});
                        dialog.setUpdateExecutionAvailable(true);
                    }
                    dialog.show();
                    QTest::qWait(20);
                    for(auto* action:dialog.findChildren<QPushButton*>()) if(action->isVisible())
                        QVERIFY(dialog.rect().contains(QRect(action->mapTo(&dialog,QPoint()),action->size())));
                    QVERIFY(dialog.grab().save(QString(ZZLOGG_UI_QM_DIR)+"/update-redesign-"+state
                        +(mode==ZzFluentUI::ZzThemeMode::Dark ? "-dark-" : "-light-")+language+".png"));
                }
            }
            qApp->removeTranslator(&translator);
        }
    }
    void longNotesKeepFooterVisibleWithBothThemes() {
        auto payload=update_fixture::payload();
        for(const auto* language:{"en","zh_CN","zh_TW"}) payload["notes"][language]=std::string(16000,'W');
        auto snapshot=availableRelease(payload);
        Configuration::get().setLanguage("en");
        auto* theme=new ZzFluentUI::ZzThemeController(qApp);
        qApp->setStyle(new ZzFluentUI::ZzFluentStyle(theme));
        for(const auto* language:{"en","zh_CN","zh_TW"}) {
          QTranslator translator;
          QVERIFY(translator.load(QString(ZZLOGG_UI_QM_DIR)+"/"+language+".qm"));
          Configuration::get().setLanguage(language); qApp->installTranslator(&translator);
          for(auto mode:{ZzFluentUI::ZzThemeMode::Light,ZzFluentUI::ZzThemeMode::Dark}) {
            theme->setMode(mode);
          for(auto downloadStatus:{DownloadStatus::Idle,DownloadStatus::Downloading,DownloadStatus::Cancelled,DownloadStatus::Verified}) {
            UpdateCheckDialog dialog;
            dialog.setSnapshot(snapshot);
            dialog.setDownloadSnapshot({downloadStatus,downloadStatus==DownloadStatus::Verified ? 100 : 25,100});
            dialog.setUpdateExecutionAvailable(true); // also covers the install button containment
            dialog.resize(600,480); dialog.show(); QCoreApplication::processEvents();
            for(auto* button:dialog.findChildren<QPushButton*>()) if(button->isVisible())
                QVERIFY(dialog.rect().contains(QRect(button->mapTo(&dialog,QPoint()),button->size())));
            if(downloadStatus==DownloadStatus::Downloading || downloadStatus==DownloadStatus::Verified) {
                auto* progress=dialog.findChild<QProgressBar*>("updateDownloadProgress");
                QVERIFY(!progress->visibleRegion().isEmpty());
            }
            QVERIFY(dialog.height()<=720); QVERIFY(dialog.width()<=1232);
            const auto captured=dialog.grab();
            QVERIFY(!captured.isNull());
            QVERIFY(captured.save(QString(ZZLOGG_UI_QM_DIR)+
                (mode==ZzFluentUI::ZzThemeMode::Dark ? "/update-download-dark-" : "/update-download-light-")+language
                +QString("-%1-%2-%3.png").arg(int(downloadStatus)).arg(QGuiApplication::platformName())
                    .arg(qRound(dialog.devicePixelRatioF()*100))));
          }
          }
          qApp->removeTranslator(&translator);
        }
    }
};
QTEST_MAIN(UpdateCheckUiTest)
#include "updatecheckuitest.moc"
