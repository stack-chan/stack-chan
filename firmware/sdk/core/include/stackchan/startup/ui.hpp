#pragma once
#include "settings.hpp"
#include "stackchan/mod.hpp"
#include "stackchan/preferences.hpp"
#include "startup_menu.hpp"
#include "volume_settings.hpp"
#include "wifi_settings.hpp"
#include "zone_settings.hpp"

namespace stackchan::startup_ui {
// An 8-bit tag changes the guest instructions without shrinking the deployed package.
// NOLINTNEXTLINE(performance-enum-size)
enum class Screen : int32_t {
    none,
    splash,
    mods,
    preview,
    settings,
    languages,
    volume,
    timezones,
    wifi,
    network,
    failure
};
enum class Owner { host, mod };
inline Owner owner;
inline StackchanContext* robot;
inline Status schedule(uint32_t delay) { return robot->lifecycle.schedule(delay); }

inline Screen screen;
inline unsigned language;
inline MainScreenHandle mounted;
inline SettingsRows settingsRows;
inline VolumeSettings volumeSettings;
inline ZoneSettings zones;
inline WifiSettings wifiSettings;
inline bool reopenWifi{};
inline bool openSettings{}, restoreSplash{};
inline StartupMenu startup;
inline BootWifi bootWifi{};
inline sc_boot_wifi_status bootReport{};
inline bool choiceButtons{};
inline bool interruptedBoot{};
inline bool failedNetwork{}, restartRequested{}, recoveryManager{};
inline uint32_t recoveryView{};
inline bool booted, closing, switching;

inline void refreshLanguage() {
    auto locale = robot->i18n.locale();
    unsigned n = locale.isOk() ? unsigned(locale.value()) : 0;
    language = n < 3 ? n : 0;
}

inline void attach(StackchanContext& ctx, Owner mode) {
    robot = &ctx;
    owner = mode;
    closing = interruptedBoot = recoveryManager = failedNetwork = false;
    reopenWifi = openSettings = restoreSplash = false;
    bootReport = {};
    refreshLanguage();
}

inline Status beginBoot();
inline Status showFailure();
inline Status splash();
inline Status checkStartup(Status, void (*rollback)() = nullptr);
inline void releaseChoice() {
    recoveryView = 0;
    if (choiceButtons && robot) {
        robot->input.button.a.onEvent(nullptr);
        robot->input.button.c.onEvent(nullptr);
    }
    choiceButtons = false;
}
inline void closed(void*) {
    auto previous = screen;
    screen = Screen::none;
    mounted = {};
    if (previous == Screen::volume && robot)
        volumeSettings.close(*robot);
    if (closing || switching || !robot)
        return;
    if (previous == Screen::failure) {
        robot->input.button.power.onEvent(nullptr);
        interruptedBoot = true;
        robot->lifecycle.cancelTimer();
        return;
    }
    if (previous == Screen::network) {
        interruptedBoot = true;
        releaseChoice();
        bootWifi.close();
        robot->lifecycle.cancelTimer();
        return;
    }

    if (previous == Screen::mods) {
        SdMods::close();
        if (recoveryManager) {
            recoveryManager = false;
            interruptedBoot = true;
            robot->lifecycle.cancelTimer();
            return;
        }
        restoreSplash = !booted;
        schedule(booted ? 20 : 1);
    } else if (previous == Screen::wifi) {
        if (wifiSettings.back() == WifiSettings::Action::remount)
            reopenWifi = true;
        else
            openSettings = true;
        schedule(1);
    } else if (previous == Screen::languages || previous == Screen::volume || previous == Screen::timezones) {
        openSettings = true;
        schedule(1);
    } else if (previous == Screen::settings) {
        restoreSplash = true;
        schedule(1);
    }
}
inline void settingsTap(void*, MainScreenHandle, WidgetHandle);
inline void startupTap(void*, MainScreenHandle, WidgetHandle);
inline Status managerPage();
inline void drawStartup(void*, MainScreenHandle view) {
    if (view.session != mounted.session)
        return;
    auto result = screen == Screen::failure   ? startup.failure(view, failedNetwork)
                  : screen == Screen::network ? startup.network(view, bootReport)
                  : screen == Screen::splash  ? startup.splash(view)
                                              : startup.manager(view);
    if (owner == Owner::host && result.isOk() && !startup.back.id &&
        (screen == Screen::failure || (screen == Screen::network && choiceButtons))) {
        const Text icon = screen == Screen::failure ? Text{"apps"} : Text{"settings"};
        result = startup.assign(startup.back, view.actionButton({}, {136, 132, 48, 44},
                                                                MainScreenHandle::ButtonAppearance::rounded,
                                                                0x2125, icon));
    }
    if (result.isOk())
        return;
    if (screen == Screen::mods && startup.page == StartupMenu::Page::installing) {
        startup.reset(result.error() == SC_IO ? StartupMenu::Page::writeFailed : StartupMenu::Page::rejected);
        managerPage();
    } else if (screen == Screen::mods && startup.page == StartupMenu::Page::list) {
        startup.reset(StartupMenu::Page::cardError);
        managerPage();
    } else if (screen == Screen::network || screen == Screen::splash)
        checkStartup(result);
    else
        view.close();
}
inline void drawSettings(void*, MainScreenHandle view) {
    if (view.session != mounted.session)
        return;
    Status result = Status::ok({});
    if (screen == Screen::volume && settingsRows.next >= SettingsHeader::steps) {
        constexpr unsigned complete = SettingsHeader::steps + 5;
        if (settingsRows.next == complete) {
            volumeSettings.timeout(*robot, view);
            return;
        }
        result = volumeSettings.build(*robot, view, settingsRows.next++ - SettingsHeader::steps);
        if (result.isOk() && settingsRows.next < complete)
            result = view.schedule(1);
    } else {
        result = settingsRows.draw(view, robot->i18n, screen == Screen::languages, language,
                                   screen == Screen::volume);
    }
    if (result.isErr())
        view.close();
}
inline Status show(Screen next, Text text, decltype(MainScreen::onTouch) touchScreen = nullptr) {
    switching = true;
    MainScreen hooks{text, nullptr, nullptr, nullptr, closed, touchScreen};
    if (next == Screen::settings || next == Screen::languages || next == Screen::volume) {
        hooks.onTap = settingsTap;
        hooks.onTimeout = drawSettings;
    }
    if (next == Screen::splash || next == Screen::mods || next == Screen::network ||
        next == Screen::failure) {
        hooks.onTap = startupTap;
        hooks.onTimeout = drawStartup;
        if (next == Screen::mods || next == Screen::network)
            hooks.onPixelScroll = [](void*, MainScreenHandle view, int pixels) {
                if (view.session != mounted.session)
                    return;
                if (screen == Screen::network)
                    startup.scrollHost(view, pixels);
                else
                    startup.scroll(view, pixels);
            };
    }
    if (next == Screen::wifi) {
        hooks.onTap = settingsTap;
        hooks.onTimeout = [](void*, MainScreenHandle view) {
            if (view.session == mounted.session && wifiSettings.tick(view, robot->i18n).isErr())
                view.close();
        };
        hooks.onPixelScroll = [](void*, MainScreenHandle view, int pixels) {
            if (view.session == mounted.session) {
                wifiSettings.scroll(pixels);
                view.schedule(1);
            }
        };
    }
    if (next == Screen::timezones) {
        hooks.onTap = settingsTap;
        hooks.onPixelScroll = [](void*, MainScreenHandle v, int pixels) {
            if (v.session == mounted.session)
                zones.scroll(v, pixels);
        };
        hooks.onTimeout = [](void*, MainScreenHandle v) {
            if (v.session == mounted.session && zones.draw(v, robot->i18n).isErr())
                v.close();
        };
    }
    if (next == Screen::volume) {
        settingsRows.next = 0;
        settingsRows.back = {};
        hooks.onSlide = [](void*, MainScreenHandle view, WidgetHandle slider, unsigned percent,
                           bool released) { volumeSettings.slide(*robot, view, slider, percent, released); };
    }
    auto h = robot->ui.setMain(hooks);
    switching = false;
    if (h.isErr())
        return Status::err(h.error());
    mounted = h.value();
    screen = next;
    return Status::ok({});
}
inline void dismiss() {
    if (mounted.session) {
        switching = true;
        mounted.close();
        switching = false;
    }
    screen = Screen::none;
    mounted = {};
}
inline Status settings(bool languages) {
    auto view = show(languages ? Screen::languages : Screen::settings, {});
    if (view.isErr())
        return view;
    settingsRows.next = 0;
    settingsRows.back = {};
    settingsRows.wifiRow = {};
    settingsRows.volumeRow = {};
    settingsRows.languageRow = {};
    for (auto& choice : settingsRows.choices)
        choice = {};
    return mounted.schedule(1);
}
inline Status wifiPage() {
    auto r = show(Screen::wifi, {});
    if (r.isErr()) {
        wifiSettings.close();
        return r;
    }
    wifiSettings.mount();
    return mounted.schedule(1);
}
inline void settingsTap(void*, MainScreenHandle view, WidgetHandle tapped) {
    if (view.session != mounted.session)
        return;
    if (screen == Screen::timezones) {
        zones.tap(view, robot->i18n, tapped);
        return;
    }
    if (screen == Screen::settings && tapped.id == settingsRows.zoneRow.id) {
        if (show(Screen::timezones, {}).isOk() && zones.open(mounted).isErr())
            mounted.close();
        return;
    }

    if (screen == Screen::wifi) {
        switch (wifiSettings.tapped(view, tapped)) {
        case WifiSettings::Action::remount:
            wifiPage();
            break;
        case WifiSettings::Action::exit:
            settings(false);
            break;
        case WifiSettings::Action::boot:
            dismiss();
            schedule(1);
            break;
        case WifiSettings::Action::stay:
            break;
        }
    } else if (screen == Screen::settings && tapped.id == settingsRows.wifiRow.id) {
        if (wifiSettings.open())
            wifiPage();
    } else if (tapped.id == settingsRows.back.id) {
        view.close();
    } else if (screen == Screen::settings && tapped.id == settingsRows.volumeRow.id) {
        if (show(Screen::volume, {}).isOk())
            mounted.schedule(1);
    } else if (screen == Screen::settings && tapped.id == settingsRows.languageRow.id) {
        settings(true);
    } else if (screen == Screen::languages) {
        constexpr Text codes[]{"ja", "en", "zh-CN"};
        for (unsigned i = 0; i < 3; ++i) {
            if (tapped.id != settingsRows.choices[i].id || i == language)
                continue;
            PreferenceBuffer<8> buffer;
            if (Preference::setText("ui", "language", codes[i], buffer).isErr())
                return;
            if (robot->i18n.setLocalizationLanguage(codes[i]).isErr())
                return;
            language = i;
            settings(true);
            return;
        }
    }
}
inline Status splash() {
    interruptedBoot = false;
    startup.reset(StartupMenu::Page::splash);
    auto result = show(Screen::splash, {});
    if (result.isOk())
        result = startup.firstSplash(mounted);
    return result.isErr() ? result : schedule(3000);
}
inline Status managerPage() {
    auto result = show(Screen::mods, {});
    return result.isErr() ? result : mounted.schedule(1);
}
inline Status enterManager() {
    if (!booted)
        robot->lifecycle.cancelTimer();
    startup.refresh();
    auto result = managerPage();
    return booted && result.isOk() ? schedule(20) : result;
}
inline void restartStartup(MainScreenHandle view) {
    if (restartRequested)
        return;
    restartRequested = true;
    if (restartFrom(view).isErr())
        restartRequested = false;
}
inline void recoveryMods() {
    startup.refresh();
    if (managerPage().isOk()) {
        recoveryManager = true;
        robot->input.button.power.onEvent(nullptr);
    }
}
inline void failurePower(const InputEvent& e) {
    if (!robot || closing || screen != Screen::failure || restartRequested || e.kind != SC_BUTTON ||
        e.code != SC_BUTTON_POWER || !e.pressed)
        return;
    auto current = detail::read<uint32_t>(SC_MAIN_CURRENT);
    if (current.isErr() || current.value() != mounted.session)
        return;
    recoveryMods();
}
inline void startupTap(void*, MainScreenHandle view, WidgetHandle target) {
    if (view.session != mounted.session || !target.id)
        return;
    using Page = StartupMenu::Page;
    if (screen == Screen::failure) {
        if (owner == Owner::host && target.id == startup.back.id)
            recoveryMods();
        else if (target.id == startup.right.id)
            restartStartup(view);
        return;
    }
    if (screen == Screen::network) {
        if (view.session != recoveryView || !bootWifi.id)
            return;
        if (owner == Owner::host && target.id == startup.back.id) {
            releaseChoice();
            bootWifi.close();
            openSettings = true;
            schedule(1);
            return;
        }
        if (target.id != startup.left.id && target.id != startup.right.id)
            return;
        auto choice = target.id == startup.left.id ? bootWifi.retry() : bootWifi.offline();
        if (choice.isOk()) {
            releaseChoice();
            schedule(1);
        }
        return;
    }
    if (screen == Screen::splash) {
        if (target.id == startup.left.id)
            enterManager();
        if (target.id == startup.right.id) {
            openSettings = true;
            schedule(1);
        }
        return;
    }
    if (screen != Screen::mods || startup.page == Page::installing)
        return;
    if (target.id == startup.back.id) {
        if (startup.page == Page::confirm || startup.page == Page::rejected ||
            startup.page == Page::writeFailed) {
            startup.refresh();
            managerPage();
        } else if (owner == Owner::host && recoveryManager) {
            SdMods::close();
            recoveryManager = false;
            showFailure();
        } else if (recoveryManager)
            restartStartup(view);
        else
            view.close();
        return;
    }
    if (startup.page == Page::list) {
        auto row = startup.selectedRow(target);
        if (row >= 0) {
            if (startup.select(unsigned(row)).isErr())
                startup.reset(Page::cardError);
            managerPage();
        }
    } else if (startup.page == Page::confirm) {
        if (target.id == startup.left.id)
            startup.refresh();
        else if (target.id == startup.right.id)
            startup.reset(Page::installing);
        else
            return;
        managerPage();
    } else if (target.id == startup.right.id) {
        if (startup.page == Page::rejected)
            startup.reset(Page::confirm);
        else
            startup.refresh();
        managerPage();
    }
}
inline void recoveryButton(const InputEvent& e) {
    if (!robot || screen != Screen::network || !recoveryView || recoveryView != mounted.session ||
        e.kind != SC_BUTTON || !e.pressed || int32_t(e.ticks - bootReport.observed_ms) <= 0)
        return;
    if (e.code == SC_BUTTON_A || e.code == SC_BUTTON_C) {
        auto result = e.code == SC_BUTTON_A ? bootWifi.retry() : bootWifi.offline();
        if (result.isOk()) {
            releaseChoice();
            schedule(1);
        }
    }
}
inline Status networkBoot() {
    if (interruptedBoot)
        return Status::ok({});
    if (!bootWifi.id) {
        auto open = BootWifi::open();
        if (open.isErr())
            return open.error() == SC_UNAVAILABLE || open.error() == SC_INVALID ? beginBoot()
                                                                                : Status::err(open.error());
        bootWifi = open.value();
    }
    sc_boot_wifi_status update{};
    auto result = bootWifi.poll(update);
    if (result.isErr())
        return result;
    if (update.state == SC_BOOT_WIFI_ONLINE || update.state == SC_BOOT_WIFI_SKIPPED) {
        if (owner == Owner::host)
            bootReport.state = update.state;
        releaseChoice();
        bootWifi.close();
        return beginBoot();
    }
    if (screen != Screen::network || update.state != bootReport.state ||
        update.attempt != bootReport.attempt) {
        releaseChoice();
        bootReport = update;
        startup.reset(StartupMenu::Page::splash);
        result = show(Screen::network, {});
        if (result.isOk())
            result = mounted.schedule(1);
        if (result.isErr()) {
            bootWifi.close();
            return result;
        }
        if (update.state == SC_BOOT_WIFI_CHOICE) {
            recoveryView = mounted.session;
            choiceButtons = true;
            robot->input.button.a.onEvent(recoveryButton);
            robot->input.button.c.onEvent(recoveryButton);
        }
    }
    return schedule(100);
}
inline Status beginBoot() {
    if (booted)
        return Status::ok({});
    dismiss();
    booted = true;
    return Status::ok({});
}
inline Status checkStartup(Status result, void (*rollback)()) {
    if (result.isOk() || !robot || interruptedBoot || closing)
        return result;
    const auto generation = mounted.session;
    auto current = detail::read<uint32_t>(SC_MAIN_CURRENT);
    if (current.isErr() || current.value() != generation)
        return Status::ok({});
    failedNetwork = !booted;
    releaseChoice();
    bootWifi.close();
    robot->lifecycle.cancelTimer();
    if (booted && rollback)
        rollback();
    current = detail::read<uint32_t>(SC_MAIN_CURRENT);
    if (current.isErr() || current.value() != generation)
        return Status::ok({});
    return showFailure();
}
inline Status showFailure() {
    startup.reset(StartupMenu::Page::splash);
    restartRequested = false;
    auto page = show(Screen::failure, {});
    if (page.isOk())
        robot->input.button.power.onEvent(failurePower);
    return page.isErr() ? page : mounted.schedule(1);
}
inline Status tick() {
    if (interruptedBoot || screen == Screen::failure || recoveryManager)
        return Status::ok({});
    if (screen == Screen::mods && !booted)
        return Status::ok({});
    if (reopenWifi) {
        reopenWifi = false;
        auto page = wifiPage();
        if (page.isErr())
            return page;
    } else if (openSettings) {
        openSettings = false;
        auto page = settings(false);
        if (page.isErr())
            return page;
    } else if (restoreSplash) {
        restoreSplash = false;
        return checkStartup(splash());
    }
    if (booted || screen == Screen::settings || screen == Screen::languages || screen == Screen::volume ||
        screen == Screen::timezones || screen == Screen::wifi)
        return Status::ok({});
    return checkStartup(networkBoot());
}
inline void close(StackchanContext& ctx) {
    closing = true;
    if (screen == Screen::failure)
        ctx.input.button.power.onEvent(nullptr);
    releaseChoice();
    bootWifi.close();
    wifiSettings.close();
    ctx.lifecycle.cancelTimer();
    dismiss();
    robot = nullptr;
    booted = false;
}
}
