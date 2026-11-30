#include "updatecheckdialog.h"
#include <QDesktopServices>
#include <QFileInfo>
#include <QUrl>
#include "configuration.h"
#include "klogg_version.h"
#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QTextBrowser>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QPainter>
#include <QApplication>
#include <QIcon>
#include <QImage>
#include <QLocale>
#include <QRegularExpression>
#include <ZzFluentUI/ZzPushButton.h>
#include <ZzFluentUI/ZzInfoBar.h>
#include <ZzFluentUI/ZzProgressRing.h>
#include <ZzFluentUI/ZzControlAppearance.h>
#include <QPushButton>
#include <QProgressBar>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <algorithm>
using namespace zzlogg::updateqt;
namespace {
QLabel* label(QWidget* parent,const char* objectName=nullptr) {
    auto* result=new QLabel(parent);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if(objectName) result->setObjectName(objectName);
    return result;
}

// Update notes are signed text, never a source of local files or network requests.
class ReleaseNotesDocument final : public QTextDocument {
public:
    using QTextDocument::QTextDocument;
protected:
    QVariant loadResource(int type, const QUrl&) override {
        // An invalid variant lets Qt's image handler fall back to reading the
        // image filename directly. A typed, empty image prevents that fallback.
        return type==QTextDocument::ImageResource ? QVariant(QImage{}) : QVariant{};
    }
};

class ReleaseNotesBrowser final : public QTextBrowser {
public:
    explicit ReleaseNotesBrowser(QWidget* parent):QTextBrowser(parent) {
        setDocument(new ReleaseNotesDocument(this));
    }
protected:
    QVariant loadResource(int, const QUrl&) override { return {}; }
};

class UpdateCard final : public QFrame {
public:
    using QFrame::QFrame;
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto border=palette().color(QPalette::Mid);
        border.setAlpha(90);
        painter.setPen(border);
        painter.setBrush(palette().color(QPalette::Base));
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),10,10);
    }
};

QString megabytes(qint64 bytes) {
    return QLocale().toString(double(std::max(qint64(0),bytes))/1'000'000.0,'f',2);
}
QString dataSize(qint64 bytes) {
    return QStringLiteral("%1 MB").arg(megabytes(bytes));
}

ZzFluentUI::ZzPushButton* button(QWidget* parent, const char* name,
    ZzFluentUI::ZzButtonAppearance appearance=ZzFluentUI::ZzButtonAppearance::Standard) {
    auto* result=new ZzFluentUI::ZzPushButton(parent);
    result->setObjectName(name);
    result->setAppearance(appearance);
    result->setAutoDefault(false);
    result->setMinimumHeight(34);
    return result;
}
}
UpdateCheckDialog::UpdateCheckDialog(QWidget* parent):QDialog(parent)
{
    setObjectName("updateCheckDialog");
    setWindowFlag(Qt::WindowContextHelpButtonHint,false);
    setWindowIcon(QIcon(QStringLiteral(":/zzlogg/icons/ZzLogg.svg")));
    auto* outer=new QVBoxLayout(this);
    outer->setContentsMargins(20,20,20,16);
    outer->setSpacing(16);

    // Keep actions reachable even when screen height or font scaling constrains the body.
    bodyScroll_=new QScrollArea(this);
    bodyScroll_->setObjectName("updateBodyScroll");
    bodyScroll_->setFrameShape(QFrame::NoFrame);
    bodyScroll_->setWidgetResizable(true);
    bodyScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body=new QWidget(bodyScroll_);
    auto* content=new QVBoxLayout(body);
    content->setContentsMargins(4,4,4,4);
    content->setSpacing(18);
    bodyScroll_->setWidget(body);
    outer->addWidget(bodyScroll_,1);

    auto* header=new QHBoxLayout;
    header->setSpacing(16);
    auto* icon=new QLabel(body);
    icon->setPixmap(windowIcon().pixmap(QSize(48,48),devicePixelRatioF()));
    icon->setFixedSize(48,48);
    header->addWidget(icon,0,Qt::AlignTop);
    auto* summary=new QVBoxLayout;
    summary->setSpacing(6);
    status_=label(body,"updateStatus");
    QFont headline=status_->font();
    headline.setPointSizeF(std::max(10.0,headline.pointSizeF())+5);
    headline.setWeight(QFont::DemiBold);
    status_->setFont(headline);
    version_=label(body,"updateVersion");
    QFont versionFont=version_->font();
    versionFont.setPointSizeF(std::max(10.0,versionFont.pointSizeF())+2);
    versionFont.setWeight(QFont::DemiBold);
    version_->setFont(versionFont);
    identity_=label(body,"updateIdentity");
    summary->addWidget(status_);
    summary->addWidget(version_);
    summary->addWidget(identity_);
    header->addLayout(summary,1);
    checking_=new ZzFluentUI::ZzProgressRing(body);
    checking_->setObjectName("updateCheckingProgress");
    checking_->setRange(0,0);
    checking_->setTextVisible(false);
    checking_->setFixedSize(28,28);
    header->addWidget(checking_,0,Qt::AlignVCenter);
    content->addLayout(header);

    hint_=label(body,"updateHint");
    content->addWidget(hint_);
    notesFrame_=new UpdateCard(body);
    notesFrame_->setObjectName("updateNotesFrame");
    auto* notesLayout=new QVBoxLayout(notesFrame_);
    notesLayout->setContentsMargins(18,16,12,12);
    notesLayout->setSpacing(8);
    notes_=new ReleaseNotesBrowser(notesFrame_);
    notes_->setReadOnly(true);
    notes_->setObjectName("updateNotes");
    notes_->setOpenLinks(false);
    notes_->setOpenExternalLinks(false);
    notes_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    notes_->setFrameShape(QFrame::NoFrame);
    notes_->setMinimumHeight(120);
    notes_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
    notes_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    notes_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    notes_->viewport()->setAutoFillBackground(false);
    notes_->document()->setDocumentMargin(2);
    notesLayout->addWidget(notes_,1);
    content->addWidget(notesFrame_,1);

    downloadStatus_=label(this,"updateDownloadStatus");
    progress_=new QProgressBar(this);
    progress_->setObjectName("updateDownloadProgress");
    progress_->setTextVisible(false);
    progress_->setFixedHeight(6);
    ZzFluentUI::ZzControlAppearance::setProgressBarAppearance(progress_,ZzFluentUI::ZzProgressBarAppearance::Thin);
    outer->addWidget(downloadStatus_);
    outer->addWidget(progress_);

    notice_=new ZzFluentUI::ZzInfoBar(body);
    notice_->setObjectName("updateNotice");
    notice_->setAnimationEnabled(false);
    notice_->setClosable(false);
    for(auto* text:notice_->findChildren<QLabel*>()) text->setTextFormat(Qt::PlainText);
    content->addWidget(notice_);
    openLog_=button(body,"updateOpenLog",ZzFluentUI::ZzButtonAppearance::Subtle);
    connect(openLog_, &QPushButton::clicked, this, [this] {
        if (!installationLogPath_.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(installationLogPath_));
    });
    content->addWidget(openLog_,0,Qt::AlignLeft);
    details_=label(body,"updateDetails");
    content->addWidget(details_);

    auto* footer=new QHBoxLayout;
    footer->setSpacing(10);
    skip_=button(this,"updateSkip",ZzFluentUI::ZzButtonAppearance::Subtle);
    later_=button(this,"updateLater");
    cancel_=button(this,"updateCancel");
    check_=button(this,"updateCheck",ZzFluentUI::ZzButtonAppearance::Accent);
    download_=button(this,"updateDownload",ZzFluentUI::ZzButtonAppearance::Accent);
    install_=button(this,"updateInstall",ZzFluentUI::ZzButtonAppearance::Accent);
    footer->addWidget(skip_);
    footer->addStretch();
    for(auto* action:{later_,cancel_,check_,download_,install_}) footer->addWidget(action);
    outer->addLayout(footer);
    connect(check_,&QPushButton::clicked,this,&UpdateCheckDialog::checkRequested);

    connect(download_,&QPushButton::clicked,this,&UpdateCheckDialog::downloadRequested);
    connect(install_,&QPushButton::clicked,this,[this] {
        if(installAvailable()) Q_EMIT installRequested();
    });
    connect(cancel_,&QPushButton::clicked,this,[this] {
        if(handoffState_==UpdateHandoffState::Preparing || handoffState_==UpdateHandoffState::Waiting)
            Q_EMIT installCancelRequested();
        else if(downloadSnapshot_.status==DownloadStatus::Downloading)
            Q_EMIT downloadCancelRequested();
        else
            Q_EMIT cancelRequested();
    });
    connect(skip_,&QPushButton::clicked,this,&UpdateCheckDialog::skipRequested);
    connect(later_,&QPushButton::clicked,this,&UpdateCheckDialog::reject);

    downloadSpeedTimer_.setInterval(1000);
    connect(&downloadSpeedTimer_,&QTimer::timeout,this,[this] {
        if(downloadSnapshot_.status!=DownloadStatus::Downloading) return;
        const auto elapsed=downloadSpeedSample_.restart();
        if(elapsed<=0) return;
        const auto received=std::max(qint64(0),downloadSnapshot_.received);
        downloadBytesPerSecond_=double(std::max(qint64(0),received-downloadSampleBytes_))*1000.0/double(elapsed);
        downloadSampleBytes_=received;
        refresh();
    });

    for(auto* muted:{identity_,details_,hint_,downloadStatus_})
        muted->setForegroundRole(QPalette::PlaceholderText);
    resize(640,300);
    refresh();
}
UpdateCheckDialog::~UpdateCheckDialog()
{
    if(!dismissed_) {
        Q_EMIT closing();
        if(handoffState_==UpdateHandoffState::Preparing || handoffState_==UpdateHandoffState::Waiting)
            Q_EMIT installCancelRequested();
        if(snapshot_.status==CheckStatus::Checking && snapshot_.presentToUser) Q_EMIT cancelRequested();
        if(downloadSnapshot_.status==DownloadStatus::Downloading) Q_EMIT downloadCancelRequested();
    }
}
void UpdateCheckDialog::setSnapshot(const CheckSnapshot& snapshot)
{
    snapshot_=snapshot;
    checkedAt_=snapshot.checkedAt>0 ? QDateTime::fromSecsSinceEpoch(snapshot.checkedAt) : QDateTime{};
    updateExecutionAvailable_=false;
    refresh();
}
void UpdateCheckDialog::setDownloadSnapshot(const DownloadSnapshot& snapshot)
{
    if(snapshot.status==DownloadStatus::Downloading) {
        if(downloadSnapshot_.status!=DownloadStatus::Downloading
            || snapshot.received<downloadSnapshot_.received || snapshot.total!=downloadSnapshot_.total) {
            downloadSampleBytes_=std::max(qint64(0),snapshot.received);
            downloadBytesPerSecond_=0;
            downloadSpeedSample_.start();
            downloadSpeedTimer_.start();
        }
    }
    else {
        downloadSpeedTimer_.stop();
        downloadSpeedSample_.invalidate();
        downloadBytesPerSecond_=0;
    }
    downloadSnapshot_=snapshot;
    updateExecutionAvailable_=false;
    refresh();
}
void UpdateCheckDialog::setUpdateExecutionAvailable(bool available)
{
    updateExecutionAvailable_=available;
    refresh();
}
void UpdateCheckDialog::setHandoffState(UpdateHandoffState state, UpdateHandoffError error)
{
    handoffState_=state;
    handoffError_=error;
    refresh();
}
bool UpdateCheckDialog::installAvailable() const
{
    if (handoffState_==UpdateHandoffState::Preparing || handoffState_==UpdateHandoffState::Waiting
        || handoffState_==UpdateHandoffState::Installing || handoffState_==UpdateHandoffState::ExitCommitted) return false;
    const bool downloadable=snapshot_.status==CheckStatus::Available && snapshot_.release
        && snapshot_.decision
        && snapshot_.decision->status==zzlogg::update::DecisionStatus::Available
        && snapshot_.decision->artifact;
    return updateExecutionAvailable_ && downloadable
        && downloadSnapshot_.status==DownloadStatus::Verified;
}
void UpdateCheckDialog::setInstallationDetail(const QString& detail, const QString& logPath)
{
    installationDetail_ = detail;
    installationLogPath_ = logPath;
    refresh();
}
void UpdateCheckDialog::refresh()
{
    setWindowTitle(tr("Check for updates"));
    const auto channel=snapshot_.channel==Channel::Stable ? tr("Stable") : tr("Preview");
    const bool hasReleaseInfo=snapshot_.release.has_value()
        && (snapshot_.status==CheckStatus::Available || snapshot_.status==CheckStatus::ManualUpdateAvailable
            || snapshot_.status==CheckStatus::ReleaseInformation || snapshot_.status==CheckStatus::Unsupported);
    const bool checking=snapshot_.status==CheckStatus::Checking;
    const bool downloading=downloadSnapshot_.status==DownloadStatus::Downloading;
    const bool handoffBusy=handoffState_==UpdateHandoffState::Preparing
        || handoffState_==UpdateHandoffState::Waiting || handoffState_==UpdateHandoffState::Installing;
    const bool checkError=snapshot_.status==CheckStatus::NetworkError
        || snapshot_.status==CheckStatus::VerificationFailed || snapshot_.status==CheckStatus::StateInvalid
        || snapshot_.status==CheckStatus::StateBusy || snapshot_.status==CheckStatus::StateWriteFailed;
    checking_->setVisible(checking);
    version_->setText(kloggVersion());
    identity_->setText(tr("%1 channel").arg(channel));

    QString text;
    switch(snapshot_.status) {
    case CheckStatus::Idle: text=tr("Ready to check for updates."); break;
    case CheckStatus::NotConfigured: text=tr("Update service is not configured."); break;
    case CheckStatus::Checking: text=tr("Checking for updates..."); break;
    case CheckStatus::Cancelled: text=tr("Update check cancelled."); break;
    case CheckStatus::UpToDate: text=tr("You are using the latest version."); break;
    case CheckStatus::Available: text=tr("A new version is available."); break;
    case CheckStatus::ManualUpdateAvailable: text=tr("A new version is available."); break;
    case CheckStatus::ReleaseInformation: text=tr("Release information is available."); break;
    case CheckStatus::Unsupported: text=tr("This release is not compatible with this installation."); break;
    case CheckStatus::NetworkError: text=tr("Unable to retrieve the update manifest. Please try again later."); break;
    case CheckStatus::VerificationFailed: text=tr("Update verification failed. Check the system clock or try again later."); break;
    case CheckStatus::StateInvalid: text=tr("Local update state cannot be read. It has not been reset."); break;
    case CheckStatus::StateBusy: text=tr("Another process is updating the local state. Please try again later."); break;
    case CheckStatus::StateWriteFailed: text=tr("Unable to save update state. No update has been accepted."); break;
    }
    status_->setText(checkError ? tr("Unable to check for updates") : text);

    QStringList meta;
    if(checkedAt_.isValid())
        meta.append(tr("Last check: %1").arg(QLocale().toString(checkedAt_.toLocalTime(),QLocale::ShortFormat)));
    QString notes;
    if(hasReleaseInfo) {
        const auto& release=snapshot_.release->manifest();
        const auto version=QString("%1.%2.%3").arg(release.version.year,2,10,QChar('0'))
            .arg(release.version.month,2,10,QChar('0')).arg(release.version.patch,2,10,QChar('0'));
        version_->setText(QStringLiteral("%1  →  %2").arg(kloggVersion(),version));
        const auto language=Configuration::get().language();
        const size_t index=language=="zh_CN" ? 1 : language=="zh_TW" ? 2 : 0;
        notes=QString::fromStdString(release.notes[index]).trimmed();
        // The release feed repeats its version as the first Markdown heading.
        // It is already shown above the card; keep the actual change sections.
        const auto firstLineEnd=notes.indexOf(QChar('\n'));
        if(notes.left(firstLineEnd).trimmed()==QStringLiteral("## [%1]").arg(version))
            notes=firstLineEnd<0 ? QString{} : notes.mid(firstLineEnd+1).trimmed();
        if(snapshot_.decision && snapshot_.decision->artifact) {
            const auto& artifact=*snapshot_.decision->artifact;
            identity_->setText(tr("%1 channel · %2 · %3").arg(channel,
                artifact.distribution==zzlogg::update::Distribution::Portable ? tr("Portable") : tr("Installer"),
                dataSize(qint64(artifact.size))));
        }
    }
    details_->setText(meta.join(QStringLiteral("  ·  ")));
    details_->setVisible(!meta.isEmpty());
    refreshNotes(notes);
    const bool hasNotes=hasReleaseInfo && !notes.trimmed().isEmpty();
    notes_->setVisible(hasNotes);
    notesFrame_->setVisible(hasNotes);
    if (notesVisible_!=hasNotes) {
        notesVisible_=hasNotes;
        const auto available=screen() ? screen()->availableGeometry().size()-QSize(48,80) : QSize(1000,800);
        resize(QSize(width(),hasNotes ? 590 : 300).boundedTo(available));
    }

    QString hintText;
    if(snapshot_.status==CheckStatus::NotConfigured)
        hintText=tr("This build cannot use the online update service.");
    else if(snapshot_.status==CheckStatus::ReleaseInformation || snapshot_.status==CheckStatus::Unsupported
        || snapshot_.status==CheckStatus::ManualUpdateAvailable)
        hintText=tr("Automatic installation is unavailable for this installation.");
    else if(installAvailable())
        hintText=tr("The update package is verified. You can install it now.");
    else if(updateExecutionAvailable_)
        hintText=tr("Download and verify the update before installing.");
    hint_->setText(hintText);
    hint_->setVisible(!hintText.isEmpty());

    cancel_->setText(tr("Cancel"));
    later_->setText(hasReleaseInfo ? tr("Remind me later") : tr("Close"));
    check_->setText(tr("Check again"));
    skip_->setText(tr("Skip this version"));

    const bool downloadable=snapshot_.status==CheckStatus::Available && snapshot_.release && snapshot_.decision
        && snapshot_.decision->status==zzlogg::update::DecisionStatus::Available && snapshot_.decision->artifact;
    const bool retry=downloadSnapshot_.status==DownloadStatus::Failed || downloadSnapshot_.status==DownloadStatus::Cancelled;
    download_->setText(retry ? tr("Retry download") : tr("Download update"));
    download_->setVisible(downloadable && !downloading && !installAvailable() && !handoffBusy);
    download_->setEnabled(downloadable && !downloading && downloadSnapshot_.status!=DownloadStatus::Verified
        && downloadSnapshot_.status!=DownloadStatus::Unavailable);
    download_->setDefault(!download_->isHidden() && download_->isEnabled() && !installAvailable());

    cancel_->setVisible(checking || downloading);
    cancel_->setEnabled(checking || downloading);
    if(downloading) cancel_->setText(tr("Cancel download"));
    else if(checking) cancel_->setText(tr("Cancel check"));

    const bool offerDismiss=hasReleaseInfo && !downloading
        && !handoffBusy;
    skip_->setVisible(offerDismiss);
    later_->setVisible(offerDismiss || (!hasReleaseInfo && !checking && !downloading && !handoffBusy));
    check_->setVisible(!hasReleaseInfo && !checking && !downloading && !handoffBusy
        && snapshot_.status!=CheckStatus::NotConfigured);
    check_->setEnabled(!check_->isHidden());
    check_->setDefault(!check_->isHidden());
    skip_->setEnabled(offerDismiss && !checking);
    later_->setEnabled(!checking && !downloading && !handoffBusy);

    QString downloadText;
    switch(downloadSnapshot_.status) {
    case DownloadStatus::Idle: break;
    case DownloadStatus::Downloading: downloadText=tr("Downloading update..."); break;
    case DownloadStatus::Verified: downloadText=tr("Download verified."); break;
    case DownloadStatus::Cancelled: downloadText=tr("Download cancelled. You can retry."); break;
    case DownloadStatus::Unavailable: downloadText=tr("This download is no longer available."); break;
    case DownloadStatus::Failed:
        switch(downloadSnapshot_.error.value_or(DownloadError::Network)) {
        case DownloadError::InsufficientSpace: downloadText=tr("Not enough disk space. Free some space and retry."); break;
        case DownloadError::Busy: downloadText=tr("Another process is downloading this package. Please retry later."); break;
        case DownloadError::InvalidPath: case DownloadError::WriteFailed:
            downloadText=tr("Unable to write the update cache. Check disk access and retry."); break;
        case DownloadError::HashMismatch: case DownloadError::SizeMismatch:
            downloadText=tr("Package verification failed. Please retry the download."); break;
        default: downloadText=tr("Unable to download the update. Please retry."); break;
        }
        break;
    }
    const bool showProgress=downloading || downloadSnapshot_.status==DownloadStatus::Verified;
    progress_->setVisible(showProgress);
    if(showProgress) {
        const auto received=std::max(qint64(0),downloadSnapshot_.received);
        const auto total=std::max(qint64(0),downloadSnapshot_.total);
        const auto percent=total>0 ? double(std::clamp(100.0L*received/total,0.0L,100.0L)) : 0.0;
        progress_->setRange(0,total>0 ? 100 : 0);
        progress_->setValue(int(percent));
        downloadText+=QStringLiteral("\n")+(total>0
            ? tr("%1 / %2 MB · %3%").arg(megabytes(received),megabytes(total),QLocale().toString(percent,'f',2))
            : tr("%1 MB received").arg(megabytes(received)));
        if(downloading)
            downloadText+=QStringLiteral(" · ")+tr("%1 MB/s").arg(QLocale().toString(downloadBytesPerSecond_/1'000'000.0,'f',2));
    }
    downloadStatus_->setText(downloadText);
    downloadStatus_->setVisible(!downloadText.isEmpty());

    install_->setText(tr("Quit and install update"));
    install_->setVisible(installAvailable() || handoffBusy);
    install_->setEnabled(installAvailable() && !handoffBusy);
    install_->setDefault(!install_->isHidden() && install_->isEnabled());

    if(handoffBusy) {
        download_->setEnabled(false);
        skip_->setEnabled(false);
        later_->setEnabled(false);
        cancel_->setText(tr("Cancel update"));
        cancel_->setVisible(true);
        cancel_->setEnabled(handoffState_!=UpdateHandoffState::Installing);
    }

    QString handoffText;
    switch(handoffState_) {
    case UpdateHandoffState::Installing:
        handoffText=tr("Installing the update. Complete any system authorization prompt and wait for the package manager to finish."); break;
    case UpdateHandoffState::Idle: break;
    case UpdateHandoffState::Preparing:
        handoffText=tr("Preparing the update. Waiting for the installer to be ready..."); break;
    case UpdateHandoffState::Waiting:
    case UpdateHandoffState::ExitCommitted:
        handoffText=tr("Closing ZzLogg and starting the update..."); break;
    case UpdateHandoffState::Cancelled:
        handoffText=tr("Update cancelled. Your session is unchanged."); break;
    case UpdateHandoffState::Failed:
        switch(handoffError_) {
        case UpdateHandoffError::Preparation:
            handoffText=tr("Unable to prepare the update. Your session is unchanged."); break;
        case UpdateHandoffError::Blocked:
            handoffText=tr("The installation directory is in use. Close other ZzLogg instances and any File Explorer or terminal windows using this directory, then try again."); break;
        case UpdateHandoffError::Abandoned:
            handoffText=tr("A previous update did not finish cleanly. Wait a moment and try again."); break;
        case UpdateHandoffError::Unavailable:
            handoffText=tr("The installation directory could not be verified. The update was not started."); break;
        case UpdateHandoffError::Commit:
            handoffText=tr("The update could not be committed. Your session is unchanged."); break;
        case UpdateHandoffError::ApprovalDeclined:
            handoffText=tr("Administrator approval was declined. No changes were made."); break;
        case UpdateHandoffError::Closed:
            handoffText=tr("Updates are not available for this installation."); break;
        case UpdateHandoffError::None:
        case UpdateHandoffError::Helper:
            handoffText=tr("The update helper could not be started. Your session is unchanged."); break;
        }
        break;
    }
    if (!installationDetail_.isEmpty()) handoffText=installationDetail_;
    QString noticeText=handoffText;
    auto severity=ZzFluentUI::ZzInfoBar::Informational;
    if(handoffState_==UpdateHandoffState::Failed) severity=ZzFluentUI::ZzInfoBar::Error;
    if(noticeText.isEmpty() && downloadSnapshot_.status==DownloadStatus::Failed) {
        noticeText=downloadText;
        severity=ZzFluentUI::ZzInfoBar::Error;
        downloadStatus_->hide();
    }
    if(noticeText.isEmpty() && checkError) {
        noticeText=text;
        severity=ZzFluentUI::ZzInfoBar::Error;
    }
    notice_->setSeverity(severity);
    notice_->setMessage(noticeText);
    notice_->setOpen(!noticeText.isEmpty());
    if(!noticeText.isEmpty()) hint_->hide();
    openLog_->setText(tr("Open installation log"));
    openLog_->setVisible(!installationLogPath_.isEmpty());
    openLog_->setEnabled(QFileInfo::exists(installationLogPath_));
}
void UpdateCheckDialog::refreshNotes(const QString& notes)
{
    if(renderedNotes_==notes) return;
    renderedNotes_=notes;
    auto content=notes;
    // Older feeds contain plain section names followed by list items.
    // Recover those headings without treating arbitrary paragraphs as markup.
    auto lines=content.split(QChar('\n'));
    static const QRegularExpression markdownStructure(QStringLiteral("(?m)^\\s{0,3}(?:#{1,6}\\s|`{3,}|~{3,})"));
    const bool hasMarkdownStructure=markdownStructure.match(content).hasMatch();
    for(int i=0;!hasMarkdownStructure && i+1<lines.size();++i) {
        const auto title=lines[i].trimmed();
        if(lines[i]!=title || title.isEmpty() || title.size()>60 || title.startsWith('#') || title.startsWith('-')
            || title.startsWith('*') || title.startsWith('>') || title.startsWith('`')) continue;
        int next=i+1;
        while(next<lines.size() && lines[next].trimmed().isEmpty()) ++next;
        if((i==0 || lines[i-1].trimmed().isEmpty()) && next<lines.size()
            && lines[next].startsWith(QStringLiteral("- ")))
            lines[i]=QStringLiteral("### ")+title;
    }
    notes_->document()->setMarkdown(lines.join(QChar('\n')),
        QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
    for(auto block=notes_->document()->begin();block.isValid();block=block.next()) {
        QTextCursor cursor(block);
        auto format=block.blockFormat();
        format.setLineHeight(145,QTextBlockFormat::ProportionalHeight);
        format.setTopMargin(format.headingLevel()>0 ? (block==notes_->document()->begin() ? 0 : 14) : 3);
        format.setBottomMargin(format.headingLevel()>0 ? 6 : 5);
        cursor.setBlockFormat(format);
        if(format.headingLevel()>0) {
            auto textFormat=block.charFormat();
            textFormat.setFontPointSize(std::max(10.0,notes_->font().pointSizeF())+1);
            textFormat.setFontWeight(QFont::DemiBold);
            cursor.select(QTextCursor::BlockUnderCursor);
            cursor.mergeCharFormat(textFormat);
        }
    }
    notes_->setTextCursor(QTextCursor(notes_->document()));
    notes_->verticalScrollBar()->setValue(0);
}
void UpdateCheckDialog::changeEvent(QEvent* event)
{
    QDialog::changeEvent(event);
    if(event->type()==QEvent::LanguageChange) refresh();
}
void UpdateCheckDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    if(screen()) resize(size().boundedTo(screen()->availableGeometry().size()-QSize(48,80)));
}
void UpdateCheckDialog::reject()
{
    if(handoffState_==UpdateHandoffState::Installing) return;
    if(handoffState_==UpdateHandoffState::Preparing || handoffState_==UpdateHandoffState::Waiting) {
        Q_EMIT installCancelRequested();
        return;
    }
    const bool cancel=snapshot_.status==CheckStatus::Checking && snapshot_.presentToUser;
    const bool cancelDownload=downloadSnapshot_.status==DownloadStatus::Downloading;
    const QPointer<UpdateCheckDialog> guard(this);
    dismissed_=true;
    Q_EMIT closing();
    if(!guard) return;
    QDialog::reject();
    if(guard && cancel) Q_EMIT cancelRequested();
    if(guard && cancelDownload) Q_EMIT downloadCancelRequested();
}
