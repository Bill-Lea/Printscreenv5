#pragma once

namespace PapyrusBindings {
    bool Register(RE::BSScript::IVirtualMachine* vm);
    void Initialize();
    void OnDataLoaded();
    void OnPostLoadGame();

    // Call once from SKSEPlugin_Load (SKSE loads plugins on the MAIN game
    // thread) so natives can later test "am I on the main thread?" - the
    // pinned SKSE TaskInterface exposes no thread-id query of its own.
    void SetMainThreadIdForCall(std::uint32_t a_id);

    // True if the calling thread is the main game thread (the thread that
    // drains the SKSE task queue). False if unknown (never initialized).
    bool IsOnMainThreadForCall();
}
