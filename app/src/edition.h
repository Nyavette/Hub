#pragma once

namespace edition {
#ifdef HUB_DEVELOPMENT
inline constexpr bool development=true;
inline constexpr auto folder=L"HubDev";
inline constexpr auto settingsKey=L"Software\\Nyavette\\HubDev";
inline constexpr auto windowClass=L"NyavetteHubDev";
inline constexpr auto startup=L"Local\\Nyavette.Hub.Dev.Startup";
#else
inline constexpr bool development=false;
inline constexpr auto folder=L"Hub";
inline constexpr auto settingsKey=L"Software\\Nyavette\\Hub";
inline constexpr auto windowClass=L"NyavetteHubPreview";
inline constexpr auto startup=L"Local\\Nyavette.Hub.Startup";
#endif
}
