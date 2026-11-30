#pragma once
#include "updatefeedback.h"
#include <memory>
#include <string>
namespace zzlogg::updater::detail {
// No Qt or application DLL dependencies; survives replacement of the GUI.
class UpdateProgressWindow final : public UpdateFeedback {
public:
    explicit UpdateProgressWindow(std::wstring logPath);
    ~UpdateProgressWindow() override;
    void stage(UpdateStage) override;
    UpdateAction failure(bool installed,bool retryAllowed,std::uint32_t error) override;
    void complete() override;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
