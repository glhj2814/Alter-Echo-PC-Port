#include "core/components.h"

#include <exception>

#include "core/hd_audio.h"
#include "core/hd_movies.h"
#include "core/hd_textures.h"

namespace ae {

ComponentRunner::ComponentRunner(std::unique_ptr<Component> component)
    : component_(std::move(component)), state_(component_->Installed() ? State::Installed : State::NotInstalled) {}

ComponentRunner::~ComponentRunner() {
    work_->Cancel();
    if (thread_.joinable()) thread_.join();
}

ComponentRunner::State ComponentRunner::Poll() {
    if (finished_) {
        thread_.join();
        finished_ = false;
        error_ = ok_ || work_->Cancelled() ? std::string() : result_;
        state_ = component_->Installed() ? State::Installed : State::NotInstalled;
    }
    return state_;
}

void ComponentRunner::Start(State state) {
    state_ = state;
    error_.clear();
    result_.clear();
    ok_ = false;
    work_ = std::make_unique<Work>();
    thread_ = std::thread([this, state] {
        try {
            ok_ = state == State::Installing ? component_->Install(*work_, result_) : component_->Remove(*work_, result_);
            if (!ok_ && result_.empty()) result_ = "It did not work.";
        } catch (const std::exception& e) {
            result_ = e.what();
        }
        finished_ = true;
    });
}

bool ComponentRunner::Install() {
    if (Busy()) return false;
    if (Poll() != State::NotInstalled && component_->Update().empty()) return false;
    if (std::string why = component_->Blocker(); !why.empty()) {
        error_ = why;
        return false;
    }
    Start(State::Installing);
    return true;
}

bool ComponentRunner::Remove() {
    if (Busy() || Poll() != State::Installed) return false;
    Start(State::Removing);
    return true;
}

void ComponentRunner::Cancel() {
    if (Busy()) work_->Cancel();
}

std::vector<std::unique_ptr<Component>> MakeComponents(const fs::path& exe_dir) {
    std::vector<std::unique_ptr<Component>> list;
    list.push_back(std::make_unique<hd::HdTextures>(exe_dir));
    list.push_back(std::make_unique<hdaudio::HdAudio>(exe_dir));
    list.push_back(std::make_unique<hdmovies::HdMovies>(exe_dir, hdmovies::Set::Moves));
    list.push_back(std::make_unique<hdmovies::HdMovies>(exe_dir, hdmovies::Set::Films));
    return list;
}

}  // namespace ae
