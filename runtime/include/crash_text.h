#pragma once

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>

// What a player reads when the game has to close: what happened and what helps, in plain words. The text for us comes below
// it, and crash_summary.json and the crash logs have all of it.
namespace CrashText {

struct Words {
    std::string_view kind;      // for the MKW100 window, which offers the button that helps
    std::string_view happened;  // empty: nobody knows
    std::string_view advice;
    bool report = true;         // false: the player can put it right alone
};

inline bool Has(std::string_view text, std::string_view part) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
    return std::search(text.begin(), text.end(), part.begin(), part.end(),
                       [&](char a, char b) { return lower(a) == lower(b); }) != text.end();
}

inline bool HasAny(std::string_view text, std::initializer_list<std::string_view> parts) {
    return std::any_of(parts.begin(), parts.end(), [&](std::string_view part) { return Has(text, part); });
}

inline Words For(std::string_view category, std::string_view details) {
    // Windows' number for "this page of the program could not be read from the drive".
    if (Has(details, "0xC0000006")) {
        return {"drive", "The drive with the game did not answer any more.",
                "Check the drive and its cable, then start the game again.", false};
    }
    // C++'s, the graphics part's and Windows' words for it. A lost graphics card that is noticed while a texture is made ends
    // with "when allowed errors are (Validation|OutOfMemory)": that is no lack of memory.
    const std::string_view reason = details.substr(0, details.find("when allowed errors are"));
    const bool noMemory = HasAny(reason, {"bad_alloc", "out of memory", "OutOfMemory", "OUT_OF_HOST_MEMORY", "OUT_OF_DEVICE_MEMORY", "failed to allocate",
                                           "0xC0000017", "0xC000012D", "GetLastError=8)", "GetLastError=14)", "GetLastError=1450)", "GetLastError=1455)"});
    if (Has(category, "saved race")) {
        return {"saved-race", "The saved race could not be loaded.",
                noMemory ? "It is still there. Close other programs, then try again."
                         : "It is still there. If it is on another drive, check that drive and its cable, then try again."};
    }
    if (noMemory) {
        return {"memory", "There was not enough free memory.",
                "Close other programs or choose fewer racers, then start the game again."};
    }
    if (Has(details, "switched back to Automatic")) {
        return {"graphics", "Vulkan stopped working.",
                "The game uses Direct3D 12 from now on. Start it again. In F10 (Screen and sound, Advanced, Graphics API) you can choose Vulkan again.", false};
    }
    if (HasAny(details, {"No supported graphics backend", "No graphics card driver"})) {
        return {"graphics", "The game found no graphics card that it can use.",
                "Install the newest driver of your graphics card, restart the PC and start the game again. It needs Direct3D 12 or Vulkan."};
    }
    if (HasAny(details, {"Device lost", "DEVICE_LOST", "DEVICE_REMOVED", "DEVICE_HUNG", "DEVICE_RESET"})) {
        return {"graphics", "The graphics card stopped answering.",
                "Start the game again. If that does not help, install the newest driver of your graphics card, and don't overclock it."};
    }
    // 1.2.0 to 1.3.0. Draws leave room now (patches/aurora/0011), so that what a picture always needs should fit.
    if (HasAny(details, {"staging overflow", "staging region overflow"})) {
        return {"memory", "There were too many racers to draw in one picture.",
                "Start the game again and choose fewer racers. Or press F10 before the race: with \"Low-detail computer racers\" on and \"Smoother "
                "picture\" off, far more fit."};
    }
    // The other ones are our own mistakes, and no driver helps.
    if (Has(category, "renderer error") && HasAny(details, {"WebGPU", "VK_ERROR", "D3D12", "DXGI"})) {
        return {"graphics", "The picture could not be drawn.", "Start the game again. The newest driver of your graphics card may help."};
    }
    if (Has(category, "Config.toml")) {
        return {"settings", "There is a mistake in the game's settings file.",
                "Correct the place named below, then start the game again. Or start MKW100.cmd and press Repair: you get new settings "
                "and keep your saves.", false};
    }
    if (Has(category, "region mismatch")) {
        return {"game-files", "The files of your disc are from another region.",
                "The game needs the version named below. Start MKW100.cmd and press Repair: it helps you to choose the right one.", false};
    }
    if (Has(category, "DVD data")) {
        return {"game-files", "The game can't find the files of your Mario Kart Wii disc.",
                "If they are on a drive that is not connected, connect it. Otherwise start MKW100.cmd and press Repair: your saves and settings stay."};
    }
    if (Has(category, "compressed file")) {
        return {"damaged-file", "One of the game's files is damaged.",
                "If you play with a mod, install the mod again. Otherwise extract your disc again with WiiCompiled."};
    }
    if (Has(category, "NAND")) {
        // nand_settings.h and console_identity.h
        if (HasAny(details, {"unreadable or invalid", "invalid console identity"})) {
            return {"save-settings", "A small file beside your saves is damaged: setting.txt.",
                    "Your licences and records are not in it. Start MKW100.cmd and press Repair: that file is put aside, and the game makes a new one."};
        }
        if (HasAny(details, {"setting.txt", "not writable", "Unable to finish"})) {
            return {"saves-locked", "The game can't write into the folder with your saves.",
                    "Look whether its drive is full or write-protected, then start the game again."};
        }
        return {"saves", "The game can't open the folder with your saves.",
                "If it is on a drive that is not connected, connect it. Otherwise start MKW100.cmd and press Repair: if you moved the MKW100 folder, "
                "it finds your saves again. If they are gone, you get a new, empty folder."};
    }
    // save_state.cpp and save_state_disk.cpp: the game refuses to go on with a saved race, before it starts.
    if (HasAny(details, {"made by another version", "race cannot go on here", "race was saved, so"})) {
        return {"saved-race", "This saved race can't go on.",
                "Only the same game can go on with it: not another version, and not after an update of Windows. Its file is still there.", false};
    }
    if (Has(details, "saved race")) {
        return {"saved-race", "The saved race can't be used.", "Its file is damaged or not there any more. You can start the game without it.", false};
    }
    if (HasAny(details, {"netplay host:", "online play is off"})) {
        return {"online", "Online play could not start.",
                "Close the other MKW100 game, if one is open, and try again. The game with your own Gecko codes can't play online.", false};
    }
    if (Has(details, "netplay:")) {
        return {"online", "The online race did not work.",
                "The reason is named below. Check the address and whether the host's game is open, then try again."};
    }
    if (Has(category, "could not start")) return {"start", "The game could not start.", "The reason is named below."};
    return {"", "", "Start it again."};
}

// "1.3.0+2027-01-03-0123456" is 1.3.0 for the player.
inline std::string Title(std::string_view version) {
    version = version.substr(0, version.find('+'));
    return version.empty() ? "MKW100" : "MKW100 " + std::string(version);
}

// canCopy: Yes and No instead of OK, and Yes opens the MKW100 window with the report already copied.
inline std::string Window(std::string_view category, std::string_view details, bool canCopy = false) {
    constexpr size_t kMostDetails = 1200;   // more would not fit on a small screen
    const Words words = For(category, details);
    std::string text(words.happened.empty() ? "The game had to close because of an error." : words.happened);
    text.append("\n\n").append(words.advice);
    if (words.report) {
        const bool known = !words.happened.empty() && words.kind != "start";
        text.append(known                   ? "\n\nDoes it keep happening? Then send us a report, please:"
                    : words.kind == "start" ? " If you can't put that right, please send us a report:"
                                            : " And please send us a report, so that we can repair it:");
        text.append(canCopy ? " the MKW100 window makes it now if you want. It has all we need, and you only paste it (Ctrl+V), for example here:"
                            : " start MKW100.cmd, press Copy report (under Help) and paste it here:");
        text.append("\ngithub.com/vinichenzo279-wq/mkw100/issues");
    }
    if (words.report && canCopy) text.append("\n\nCopy the report now?");
    text.append("\n\nTechnical details:\n").append(category.empty() ? "a fatal error occurred" : category);
    if (!details.empty()) {
        text.append("\n").append(details.substr(0, kMostDetails));
        if (details.size() > kMostDetails) text.append(" ...");
    }
    return text;
}

}  // namespace CrashText
