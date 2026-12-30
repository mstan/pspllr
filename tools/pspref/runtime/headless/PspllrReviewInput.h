// SPDX-License-Identifier: GPL-3.0-only
// Included once by WindowsHeadlessHost.cpp, inside its namespace, in developer builds.
#pragma once
bool ReviewResizePending() { return resizePending && window && !IsIconic(window); }

std::vector<std::pair<std::string, std::string>> ReviewControllers() {
	std::vector<std::pair<std::string, std::string>> list = {{"keyboard", "Keyboard"}};
	if (InitSDLController(true)) {
		// Some drivers report their pads a moment after SDL starts.
		std::vector<ri_device> devices;
		for (int i = 0; i < 10; ++i) {
			devices = sdlControllers.Snapshot();
			Sleep(50);
		}
		for (const ri_device &device : devices) list.emplace_back("sdl:" + std::string(device.physical_key), device.name);
		sdlControllers.Shutdown();
		FreeLibrary(sdlModule);
		sdlModule = nullptr;
		return list;
	}
	// Without the bundled SDL2 the runtime still reads XInput slots.
	const HMODULE library = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!library) return list;
	getPad = reinterpret_cast<GetPad>(GetProcAddress(library, "XInputGetState"));
	for (int slot = 0; slot < 4; ++slot) {
		ri_device device{};
		if (XInputDevice(slot, device)) list.emplace_back("xinput:" + std::to_string(slot), device.name);
	}
	getPad = nullptr;
	FreeLibrary(library);
	return list;
}
