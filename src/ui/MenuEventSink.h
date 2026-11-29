#pragma once
#include "capture/CancellationToken.h"
#include <atomic>
#include <mutex>   // tokenMutex_ — was relying on the PCH pulling this in
#include <set>
#include <string>

// ============================================================
// MenuEventSink
// Listens for MenuOpenCloseEvent and cancels an active capture
// when the player opens a game menu that pauses the game or takes
// input (inventory, map, dialogue, etc.). Menus that open on their
// own without pausing (QuickLoot's LootMenu, HUD overlays) are left
// alone so they cannot cut a long video recording short.
// Holds a *weak* reference to the capture token so expired
// sessions are silently ignored.
// ============================================================
class MenuEventSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    static MenuEventSink* GetSingleton();

    void Register();
    void Unregister();
    bool IsRegistered() const { return registered_.load(); }

    // Called by CaptureSession when a capture begins/ends.
    void SetCaptureToken(CancellationToken::WeakPtr token);
    void ClearCaptureToken();

    // Mirror of UIController::AreHidden() — sink only fires when true.
    void SetMenusHidden(bool hidden) { menusHidden_.store(hidden); }
    bool AreMenusHidden() const noexcept { return menusHidden_.load(); }

    // Cached game-pause state -- updated on every menu open/close event.
    // Use this instead of querying C++ menu state repeatedly from Papyrus.
    bool IsGamePaused() const noexcept { return isPaused_.load(); }

    // Self-heal: the engine's own pause counter (UI::GameIsPaused, read on
    // the main thread by the caller) is authoritative. If the engine says
    // the game is NOT paused, forget every pausing menu we think is open -
    // a missed or unclassifiable close event can no longer leave the cached
    // state stuck on "paused".
    void ResyncPaused(bool a_enginePaused);

    // The known pausing-menu names (shared with PanoramaCapture's
    // unpause step).
    static const std::set<std::string>& GetPauseOrInputMenus() noexcept
    {
        return kPauseOrInputMenus;
    }

    RE::BSEventNotifyControl ProcessEvent(
        const RE::MenuOpenCloseEvent*,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;

private:
    MenuEventSink() = default;
    ~MenuEventSink() = default;
    MenuEventSink(const MenuEventSink&)            = delete;
    MenuEventSink& operator=(const MenuEventSink&) = delete;

    bool ShouldIgnoreMenu(const RE::BSFixedString& name) const;
    bool IsPauseOrInputMenu(const RE::BSFixedString& name) const;

    std::atomic<bool>            registered_{false};
    std::atomic<bool>            menusHidden_{false};
    mutable std::mutex           tokenMutex_;
    CancellationToken::WeakPtr   captureToken_;
    std::atomic<bool>            isPaused_{false};

    // Pausing menus currently open, recorded by name when they OPEN. A
    // close is matched against this set instead of re-classifying the
    // menu: by the time the close event fires the menu object may already
    // be destroyed (Loading Menu after coc), so its kPausesGame flag can no
    // longer be read. isPaused_ == !openPauseMenus_.empty().
    std::set<std::string>        openPauseMenus_;
    mutable std::mutex           pauseMutex_;

    // Menus that should NOT cancel a capture
    static const std::set<std::string> kIgnoredMenus;

    // Menus that indicate pause or text input — trigger UI restore
    static const std::set<std::string> kPauseOrInputMenus;
};
