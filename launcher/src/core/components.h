#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/util.h"
#include "core/work.h"

// Optional installs: extras the player can add and remove on their own page. To add one, write a class with the
// functions below and return it from MakeComponents (components.cpp); the page appears by itself with the first one.
namespace ae {

class Component {
public:
    virtual ~Component() = default;
    virtual std::string Name() const = 0;
    virtual std::string Description() const = 0;
    virtual uint64_t DiskBytes() const = 0;  // what it takes once installed, roughly

    // sizes the player can pick from, none: there is one. What is picked counts for the next Install
    struct Size {
        const char* name;
        const char* help;  // one plain sentence
    };
    virtual std::vector<Size> Sizes() const { return {}; }
    virtual int Picked() const { return 0; }
    virtual void Pick(int) {}
    // the one for a graphics card with this much memory of its own and a picture of so many lines; picked until the player does
    virtual int Suits(uint64_t, uint32_t) const { return 0; }
    virtual void Suggest(int) {}
    // Installed, and Install would make another one now, because it is older or the player picked another size: what to
    // tell the player. Empty: nothing to do. Asked every frame
    virtual std::string Update() { return {}; }
    // What is on disk decides, not a remembered flag. Asked at the start and after each action
    virtual bool Installed() = 0;
    // why it cannot be installed now, empty when it can
    virtual std::string Blocker() { return {}; }

    // On a thread of their own. They tell work how far they are and return soon after work.Cancelled(). False with the
    // reason when it did not happen; a failed or stopped Install leaves nothing behind that Installed() would take
    // for a finished one, and one that was there keeps working until the new one takes its place. Files from the internet come only through DownloadVerified (download.h).
    virtual bool Install(Work& work, std::string& error) = 0;
    virtual bool Remove(Work& work, std::string& error) = 0;
};

// one component with its thread, used from the window's thread only
class ComponentRunner {
public:
    enum class State { NotInstalled, Installing, Removing, Installed };

    explicit ComponentRunner(std::unique_ptr<Component> component);
    ~ComponentRunner();  // stops the work and waits for it

    Component& Info() { return *component_; }
    State Poll();  // each frame; takes in finished work
    bool Busy() const { return thread_.joinable(); }
    bool Install();  // also an update; false when it is busy, blocked or already there
    bool Remove();
    void Cancel();
    const Work& Progress() const { return *work_; }
    bool Stopping() const { return work_->Cancelled(); }
    const std::string& Error() const { return error_; }  // of the last action, empty when it worked or was stopped

private:
    void Start(State state);
    std::unique_ptr<Component> component_;
    std::unique_ptr<Work> work_ = std::make_unique<Work>();
    std::thread thread_;
    std::atomic<bool> finished_{false};
    State state_;
    std::string error_, result_;  // result_ is the thread's until finished_
    bool ok_ = false;
};

// the components of this version, for the game in exe_dir
std::vector<std::unique_ptr<Component>> MakeComponents(const fs::path& exe_dir);

}  // namespace ae
