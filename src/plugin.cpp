// plugin.cpp — PrintScreen v5.0 (refactored)

#include "PCH.h"
#include "Config.h"
#include "logger.h"
#include "VersionInfo.h"
#include "papyrus/Bindings.h"
#include "Native/PrintscreenJson.h"
#include "capture/TempFileGuard.h"

namespace
{
    constexpr std::string_view kPluginName = "Printscreen"sv;
    // kPluginVersion comes from the generated VersionInfo.h (CMake project VERSION).
}

extern "C" __declspec(dllexport)
bool SKSEAPI SKSEPlugin_Load(const SKSE::LoadInterface* a_skse)
{
    SKSE::Init(a_skse);

    // Cache the main-thread ID now: SKSE loads plugins on the main game
    // thread. Used by GameThread::RunOnMainThread to detect the
    // "already on main thread" case and skip the task-queue round trip.
    PapyrusBindings::SetMainThreadIdForCall(::GetCurrentThreadId());

    Config::Initialize();
    logger::SetupLog();

    logger::info("Printscreen: SKSEPlugin_Load starting (v{} refactored)", Printscreen::kPluginVersionString);

    const auto& unknownKeys = Config::GetUnknownKeys();
    for (const auto& k : unknownKeys) {
        logger::warn("Unknown INI key: '{}'", k);
    }

    logger::info("Runtime: {}", a_skse->RuntimeVersion().string());

    if (a_skse->IsEditor()) {
        logger::error("Creation Kit not supported");
        return false;
    }

    if (a_skse->RuntimeVersion() < SKSE::RUNTIME_SSE_1_5_39) {
        logger::error("Unsupported runtime version");
        return false;
    }

    auto* papyrus = SKSE::GetPapyrusInterface();
    if (!papyrus) {
        logger::error("Failed to get Papyrus interface");
        return false;
    }

    if (!papyrus->Register(PapyrusBindings::Register)) {
        logger::error("Failed to register Papyrus functions");
        return false;
    }

    if (!papyrus->Register(PrintscreenJson::Register)) {
        logger::error("Failed to register Printscreen JSON Papyrus functions");
        return false;
    }

    auto* messaging = SKSE::GetMessagingInterface();
    if (messaging) {
        messaging->RegisterListener(
            [](SKSE::MessagingInterface::Message* msg) {
                switch (msg->type) {
                case SKSE::MessagingInterface::kDataLoaded:
                    PapyrusBindings::OnDataLoaded();
                    break;

                case SKSE::MessagingInterface::kPostLoadGame:
                case SKSE::MessagingInterface::kNewGame:
                    PapyrusBindings::OnPostLoadGame();
                    break;

                default:
                    break;
                }
            });
    }

    logger::info("Printscreen v{} loaded successfully", Printscreen::kPluginVersionString);
    return true;
}

SKSEPluginInfo(
    .Version = Printscreen::kPluginVersion,
    .Name = "Printscreen",
    .Author = "William G Lea",
    .StructCompatibility = SKSE::StructCompatibility::Independent,
    .RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary
)