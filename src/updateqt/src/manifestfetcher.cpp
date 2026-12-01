#include "zzlogg/updateqt/manifestfetcher.h"
#include "networkpolicy_p.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
namespace zzlogg::updateqt {
using detail::allowed;
using detail::redirectStatus;
using detail::validLocation;
namespace {
constexpr qsizetype limit = 256 * 1024;
const QUrl refUrl(QStringLiteral("https://api.github.com/repos/jackfahdin/ZzLogg/git/ref/heads/update-feed"));
}
ManifestFetcher::ManifestFetcher(QObject* parent) : ManifestFetcher(new QNetworkAccessManager,30000,10000,parent) {}
ManifestFetcher::ManifestFetcher(QNetworkAccessManager* transport,int totalMs,int inactivityMs,QObject* parent)
    : QObject(parent),transport_(transport),totalMs_(qMax(1,totalMs)),inactivityMs_(qMax(1,inactivityMs))
{
    Q_ASSERT(transport_);
    transport_->setParent(this);
    total_.setSingleShot(true);
    inactivity_.setSingleShot(true);
    connect(&total_,&QTimer::timeout,this,[this]{ fail(FetchError::Timeout); });
    connect(&inactivity_,&QTimer::timeout,this,[this]{ fail(FetchError::Timeout); });
}
ManifestFetcher::~ManifestFetcher()
{
    active_=false;
    releaseReply();
}
void ManifestFetcher::releaseReply()
{
    ++generation_;
    if (reply_) {
        auto* old=reply_.data();
        reply_.clear();
        disconnect(old,nullptr,this,nullptr);
        if (!old->isFinished()) old->abort();
        old->deleteLater();
    }
}
bool ManifestFetcher::supportsLatestResolution(const QUrl& url)
{
    return url == QUrl(QStringLiteral("https://raw.githubusercontent.com/jackfahdin/ZzLogg/update-feed/stable.json"))
        || url == QUrl(QStringLiteral("https://raw.githubusercontent.com/jackfahdin/ZzLogg/update-feed/preview.json"));
}
bool ManifestFetcher::requestAllowed(const QUrl& url) const
{
    // This narrow exception is only for the ref lookup, never for artifacts or redirects.
    return resolving_ ? url == refUrl : allowed(url,hosts_,environment_);
}
void ManifestFetcher::start(const QUrl& url,const std::vector<std::string>& hosts,bool resolveLatest)
{
    // A new start supersedes the previous operation without a stale terminal signal.
    active_=false;
    total_.stop(); inactivity_.stop(); releaseReply();
    hosts_=hosts; bytes_.clear(); redirects_=0; active_=true;
    if (!allowed(url,hosts_,environment_)) { fail(FetchError::InvalidUrl); return; }
    manifestUrl_=url;
    resolving_=resolveLatest && supportsLatestResolution(url);
    total_.start(totalMs_);
    request(resolving_ ? refUrl : url);
}
void ManifestFetcher::request(const QUrl& url)
{
    if (!requestAllowed(url)) { fail(FetchError::InvalidUrl); return; }
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute,false);
    request.setRawHeader("User-Agent","ZzLogg-Updater");
    request.setRawHeader("Accept-Encoding","identity");
    request.setRawHeader("Accept","application/json");
    request.setTransferTimeout(inactivityMs_);
    reply_=transport_->get(request);
    reply_->setReadBufferSize(16*1024);
    const auto generation=generation_;
    auto current=[this,generation]{ return active_ && reply_ && generation_==generation; };
    connect(reply_,&QNetworkReply::metaDataChanged,this,[this,current]{ if(current()) headers(); });
    connect(reply_,&QNetworkReply::readyRead,this,[this,current]{ if(current()) consume(); });
    connect(reply_,&QNetworkReply::sslErrors,this,[this,current](const QList<QSslError>&){
        if(current()) fail(FetchError::Tls);
    });
    connect(reply_,&QNetworkReply::finished,this,[this,current]{ if(current()) finish(); });
    inactivity_.start(inactivityMs_);
}
bool ManifestFetcher::headers()
{
    if (!active_ || !reply_) return false;
    if (!requestAllowed(reply_->url())) { fail(FetchError::InvalidUrl); return false; }
    const auto encoding=reply_->rawHeader("Content-Encoding").trimmed().toLower();
    if (!encoding.isEmpty() && encoding != "identity") { fail(FetchError::Http); return false; }
    if (reply_->hasRawHeader("Content-Length")) {
        const auto value=reply_->rawHeader("Content-Length");
        bool numeric=!value.isEmpty();
        for (const char ch:value) numeric=numeric && ch>='0' && ch<='9';
        bool ok=false;
        const auto length=value.toULongLong(&ok);
        if (!numeric || !ok) { fail(FetchError::Http); return false; }
        if (length > quint64(limit)) { fail(FetchError::TooLarge); return false; }
    }
    return true;
}
void ManifestFetcher::consume()
{
    if (!headers()) return;
    while (reply_->bytesAvailable()>0) {
        const auto chunk=reply_->read(qMin(qsizetype(8192),limit+1-bytes_.size()));
        if (chunk.isEmpty()) break;
        bytes_.append(chunk);
        if (bytes_.size()>limit) { fail(FetchError::TooLarge); return; }
        inactivity_.start(inactivityMs_);
    }
}
void ManifestFetcher::finish()
{
    const QPointer<ManifestFetcher> guard(this);
    const auto generation=generation_;
    consume();
    // A failure slot can synchronously destroy us or start a replacement request.
    if (!guard || generation_!=generation || !active_ || !reply_) return;
    if (reply_->error()!=QNetworkReply::NoError) {
        const auto error=reply_->error();
        fail(error==QNetworkReply::SslHandshakeFailedError ? FetchError::Tls
            : error==QNetworkReply::TimeoutError ? FetchError::Timeout : FetchError::Network);
        return;
    }
    const auto status=reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (redirectStatus(status)) {
        if (resolving_) { fail(FetchError::Redirect); return; }
        const auto location=reply_->rawHeader("Location");
        if (redirects_>=3 || !validLocation(location)) { fail(FetchError::Redirect); return; }
        const auto target=reply_->url().resolved(QUrl::fromEncoded(location,QUrl::StrictMode));
        if (!allowed(target,hosts_,environment_)) { fail(FetchError::Redirect); return; }
        ++redirects_;
        releaseReply(); bytes_.clear(); request(target);
        return;
    }
    if (status!=200 || bytes_.isEmpty()) { fail(FetchError::Http); return; }
    if (reply_->hasRawHeader("Content-Length")
        && reply_->rawHeader("Content-Length").toULongLong()!=quint64(bytes_.size())) {
        fail(FetchError::Http); return;
    }
    if (resolving_) {
        const auto ref=QJsonDocument::fromJson(bytes_).object();
        const auto object=ref.value(QStringLiteral("object")).toObject();
        const auto sha=object.value(QStringLiteral("sha")).toString();
        static const QRegularExpression commit(QStringLiteral("\\A[0-9a-fA-F]{40}\\z"));
        if (ref.value(QStringLiteral("ref")).toString()!=QStringLiteral("refs/heads/update-feed")
            || object.value(QStringLiteral("type")).toString()!=QStringLiteral("commit")
            || !commit.match(sha).hasMatch()) {
            fail(FetchError::Http); return;
        }
        // Construct the immutable URL ourselves; the API cannot choose another source.
        auto path=manifestUrl_.path();
        path.replace(QStringLiteral("/update-feed/"),QStringLiteral("/")+sha+QStringLiteral("/"));
        manifestUrl_.setPath(path);
        releaseReply(); bytes_.clear(); resolving_=false;
        request(manifestUrl_); // Keep the original total deadline across both requests.
        return;
    }
    active_=false; total_.stop(); inactivity_.stop(); releaseReply();
    const auto result=std::move(bytes_);
    Q_EMIT succeeded(result);
}
void ManifestFetcher::fail(FetchError error)
{
    if (!active_) return;
    active_=false; total_.stop(); inactivity_.stop(); releaseReply(); bytes_.clear();
    Q_EMIT failed(error);
}
void ManifestFetcher::cancel() { fail(FetchError::Cancelled); }
}
