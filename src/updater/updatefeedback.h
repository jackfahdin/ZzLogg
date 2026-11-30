#pragma once
#include <cstdint>
namespace zzlogg::updater::detail {
enum class UpdateStage { Closing, Installing, Restarting };
enum class UpdateAction { Close, Retry, Refresh };
// Called only by the relay worker. The production implementation owns an
// independent UI thread; fixture implementations observe the same lifecycle.
class UpdateFeedback {
public:
    virtual ~UpdateFeedback()=default;
    virtual void stage(UpdateStage)=0;
    virtual UpdateAction failure(bool installed,bool retryAllowed,std::uint32_t error)=0;
    virtual void complete()=0;
};
}
