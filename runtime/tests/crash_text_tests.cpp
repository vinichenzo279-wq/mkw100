#include "crash_text.h"

#include <cstdio>
#include <stdexcept>

// With two words (category, details) it prints what the game's window would say.
static void Check(std::string_view kind, std::string_view category, std::string_view details) {
    const CrashText::Words words = CrashText::For(category, details);
    if (words.kind != kind) {
        throw std::runtime_error(std::string(category) + ": " + std::string(words.kind) + " instead of " + std::string(kind));
    }
    const std::string text = CrashText::Window(category, details);
    for (const std::string_view part : {words.happened, words.advice, category, details.substr(0, 200)}) {
        if (text.find(part) == std::string::npos) throw std::runtime_error(std::string(category) + ": missing in the window: " + std::string(part));
    }
    if ((text.find("github.com/") != std::string::npos) != words.report) throw std::runtime_error(std::string(category) + ": the report");
    const std::string asks = CrashText::Window(category, details, true);
    if ((asks.find("Copy the report now?") != std::string::npos) != words.report) throw std::runtime_error(std::string(category) + ": the question");
    if (words.report && asks.find("MKW100.cmd, press Copy report") != std::string::npos) throw std::runtime_error(std::string(category) + ": two ways at once");
    if (words.advice.empty() || (words.happened.empty() != kind.empty())) throw std::runtime_error(std::string(category) + ": no words");
}

int main(int argc, char** argv) {
    if (argc == 3) {
        std::fputs(CrashText::Window(argv[1], argv[2]).c_str(), stdout);
        return 0;
    }
    try {
        // The categories are the ones that ShowRuntimeFatalPopup is called with.
        Check("", "a native crash occurred", "A native Windows exception (0xC0000005) occurred while executing fn_80123456.");
        Check("drive", "a native crash occurred", "A native Windows exception (0xC0000006) occurred.");
        Check("", "Missing translated function", "The game stopped because it tried to execute guest address 0x0, but that function was not translated or registered.");
        Check("", "the guest operating system reported a panic", "");
        Check("", "the runtime exited with an error", "The game stopped after reporting a fatal error.");
        Check("memory", "an unhandled C++ exception occurred", "Unhandled C++ exception: std::bad_alloc");
        Check("memory", "it could not start", "CreateFileMapping for guest RAM failed (GetLastError=1455)");
        Check("start", "it could not start", "CreateFileMapping for guest RAM failed (GetLastError=87)");
        Check("memory", "Aurora reported a fatal renderer error", "WebGPU error OutOfMemory: D3D12 create resource failed with E_OUTOFMEMORY");
        Check("memory", "Aurora reported a fatal renderer error", "vkAllocateMemory failed with VK_ERROR_OUT_OF_DEVICE_MEMORY");
        Check("saved-race", "the saved race could not be read", "The drive with the saved race stopped answering. The file is as it was: try again.");
        Check("saved-race", "the saved race could not be loaded", "std::bad_alloc. The file is as it was: close other programs and try again.");
        Check("graphics", "Aurora reported a fatal renderer error", "VK_ERROR_DEVICE_LOST\nThe graphics API was switched back to Automatic, which uses Direct3D 12. Start the game again.");
        Check("graphics", "Aurora reported a fatal renderer error", "Device lost: DXGI_ERROR_DEVICE_HUNG");
        // What the graphics library (Dawn) says when it notices the lost card while it makes a texture.
        Check("graphics", "Aurora reported a fatal renderer error", "Device lost: DXGI_ERROR_DEVICE_REMOVED\n - handling unexpected error type DeviceLost when allowed errors are (Validation|OutOfMemory).");
        Check("graphics", "Aurora reported a fatal renderer error", "WebGPU error 2: [Texture] usage is not valid");
        Check("", "Aurora reported a fatal renderer error", "invalid blend factor 12");
        Check("", "the game called an unimplemented graphics function", "GXSetCoPlanar");
        Check("memory", "Aurora reported a fatal renderer error", "fifo::write_data: failed to allocate 4096 bytes");
        Check("memory", "Aurora reported a fatal renderer error", "Uniform staging overflow: 209719040 of 209715200 bytes");
        Check("graphics", "it could not start", "No supported graphics backend is available: Failed to create adapter");
        Check("settings", "Config.toml is invalid", "Edit Config.toml at line 3, column 1.");
        Check("game-files", "DVD data is unavailable", "No DVD root is configured");
        Check("game-files", "DVD region mismatch", "The game files are from another region.");
        Check("damaged-file", "corrupt compressed file", "The game stopped decoding a malformed Yaz0 file.");
        Check("saves", "NAND initialization failed", "Configured NAND root is not an existing directory\n\nPath: D:/mkw100/play/UserData/NAND");
        Check("save-settings", "NAND initialization failed", "Existing NAND setting.txt is unreadable or invalid (file is all zeros); restore it from this console's backup");
        Check("saves-locked", "NAND initialization failed", "Cannot persist NAND setting.txt; check NAND directory permissions");
        Check("saved-race", "it could not start", "The saved races were made by another version of the game. Only the version that saved a race can go on with it.");
        Check("saved-race", "it could not start", "The system was updated after this race was saved, so the game cannot go on with it (a.mkwstate).");
        Check("saved-race", "it could not start", "There is no saved race in D:/mkw100/play/UserData/SaveStates.");
        Check("online", "it could not start", "netplay host: cannot use UDP port 7100 (in use?)");
        Check("online", "it could not start", "online play is off in the game with your own Gecko codes; use a game without them");
        Check("online", "it could not start", "netplay: no answer from the host at 192.0.2.1:7777");
        Check("start", "it could not start", "No translated function registered at address 0x80006044");

        if (CrashText::Window("x", std::string(5000, 'd')).size() > 1700) throw std::runtime_error("the window gets too long");
        if (CrashText::Window("", "").find("a fatal error occurred") == std::string::npos) throw std::runtime_error("nothing known at all");
        if (CrashText::Title("1.3.0+2027-01-03-0123456") != "MKW100 1.3.0" || CrashText::Title("1.3.0") != "MKW100 1.3.0" || CrashText::Title("") != "MKW100") throw std::runtime_error("title");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return 0;
}
