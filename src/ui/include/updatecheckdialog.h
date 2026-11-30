#pragma once
#include <QDialog>
#include <QDateTime>
#include <QElapsedTimer>
#include <QTimer>
#include "zzlogg/updateqt/updateservice.h"
#include "zzlogg/updateqt/updatedownloadservice.h"
class QLabel;
class QPushButton;
class QTextBrowser;
class QScrollArea;
namespace ZzFluentUI { class ZzInfoBar; class ZzProgressRing; }
class QProgressBar;
class QFrame;
class UpdateCheckDialog : public QDialog {
    Q_OBJECT
public:
    enum class UpdateHandoffState { Idle, Preparing, Waiting, ExitCommitted, Cancelled, Failed, Installing };
    enum class UpdateHandoffError { None, Preparation, Blocked, Abandoned, Unavailable, Helper, Commit,
        ApprovalDeclined, Closed };
    explicit UpdateCheckDialog(QWidget* parent=nullptr);
    ~UpdateCheckDialog() override;
    void setSnapshot(const zzlogg::updateqt::CheckSnapshot&);
    void setDownloadSnapshot(const zzlogg::updateqt::DownloadSnapshot&);
    void setUpdateExecutionAvailable(bool available);
    void setHandoffState(UpdateHandoffState state,
                         UpdateHandoffError error=UpdateHandoffError::None);
    void setInstallationDetail(const QString& detail, const QString& logPath = {});
Q_SIGNALS:
    void checkRequested();
    void cancelRequested();
    void skipRequested();
    void downloadRequested();
    void downloadCancelRequested();
    void installRequested();
    void installCancelRequested();
    void closing();
protected:
    void changeEvent(QEvent*) override;
    void showEvent(QShowEvent*) override;
    void reject() override;
private:
    void refresh();
    bool installAvailable() const;
    void refreshNotes(const QString& notes);
    bool dismissed_=false;
    bool updateExecutionAvailable_=false;
    UpdateHandoffState handoffState_=UpdateHandoffState::Idle;
    UpdateHandoffError handoffError_=UpdateHandoffError::None;
    QString installationDetail_;
    QString installationLogPath_;
    zzlogg::updateqt::CheckSnapshot snapshot_;
    zzlogg::updateqt::DownloadSnapshot downloadSnapshot_;
    QTimer downloadSpeedTimer_;
    QElapsedTimer downloadSpeedSample_;
    qint64 downloadSampleBytes_=0;
    double downloadBytesPerSecond_=0;
    QDateTime checkedAt_;
    QLabel *identity_, *status_, *version_, *details_, *hint_, *downloadStatus_, *notesTitle_;
    ZzFluentUI::ZzInfoBar* notice_;
    ZzFluentUI::ZzProgressRing* checking_;
    QScrollArea* bodyScroll_;
    QString renderedNotes_;
    bool notesVisible_ = false;
    QProgressBar* progress_;
    QTextBrowser* notes_;
    QFrame* notesFrame_;
    QPushButton *cancel_, *later_, *skip_, *download_, *install_, *openLog_, *check_;
};
