// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Runs the shipped keyboard without the emulator, for osk_test.py: commands on stdin,
// answers on stdout.
#include "dialog_canvas.h"
#include "PspllrOskDraw.h"
using namespace PspllrOsk;

int main(int argc, char **argv) {
	if (argc != 2) return 2;
	const std::string assets = std::string(argv[1]) + "/";
	Fonts fonts;
	Dictionary dictionary;
	if (!fonts.Load(Read<std::vector<uint8_t>>(assets + "BIZUDPGothic-Bold.ttf"), Read<std::vector<uint8_t>>(assets + "NanumGothic-Bold.ttf")) ||
		!dictionary.Load(Read<std::string>(assets + "skk-ja.dic"))) return 3;
	Keyboard k;
	k.dictionary = &dictionary;
	k.advance = [&](char16_t c) { return fonts.Advance(c, kFieldSize); };
	View view;
	Software canvas;
	auto find = [&](auto wanted) {
		const auto keys = k.Keys();
		for (int i = 0; i < (int)keys.size(); ++i) if (wanted(keys[i])) return i;
		return -1;
	};
	// Only button presses, as a player has.
	auto walk = [&](int target) {
		for (int i = 0; i < 12 && k.Keys()[k.selected].row != k.Keys()[target].row; ++i) k.Handle(Press::Down);
		for (int i = 0; i < 12 && k.selected != target; ++i) k.Handle(Press::Right);
		return k.selected == target;
	};
	static const std::map<std::string, Press> presses = {{"up", Press::Up}, {"down", Press::Down}, {"left", Press::Left}, {"right", Press::Right}, {"push", Press::Push},
		{"cancel", Press::Cancel}, {"erase", Press::Erase}, {"space", Press::Space}, {"enter", Press::Enter}, {"mode", Press::Mode}, {"l", Press::CursorLeft}, {"r", Press::CursorRight}};
	std::string line;
	while (std::getline(std::cin, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		std::istringstream in(line);
		std::string op, rest;
		in >> op;
		auto tail = [&] { std::getline(in >> std::ws, rest); return Wide(rest); };
		if (op == "open") {
			int ui, field, lines, limit;
			uint32_t mask;
			in >> ui >> field >> std::hex >> mask >> std::dec >> lines >> limit;
			k.Begin(ui, field, mask, lines, limit, tail());
			std::cout << "ok\n";
		} else if (op == "title") { view.title = tail(); std::cout << "ok\n"; }
		else if (op == "cross") { in >> view.crossConfirms; std::cout << "ok\n"; }
		else if (op == "after") { in >> canvas.after; std::cout << "ok\n"; }
		else if (op == "words") { int on; in >> on; k.dictionary = on ? &dictionary : nullptr; std::cout << "ok\n"; }
		else if (op == "press") {
			std::string name;
			while (in >> name) k.Handle(presses.at(name));
			std::cout << "ok\n";
		} else if (op == "key") {   // walks to an action's key and presses it
			int action;
			in >> action;
			const int at = find([&](const Key &key) { return (int)key.action == action; });
			if (at < 0 || !walk(at)) { std::cout << "missing\n"; continue; }
			k.Handle(Press::Push);
			std::cout << "ok\n";
		} else if (op == "type") {  // taps each character out on the current page
			bool ok = true;
			for (char16_t c : tail()) {
				const Text one(1, c);
				const int at = find([&](const Key &key) { return key.action == Do::Type && std::find(key.cycle.begin(), key.cycle.end(), one) != key.cycle.end(); });
				if (at < 0) { ok = false; break; }
				if (k.pending) k.Handle(Press::CursorRight);
				ok = ok && walk(at);
				const auto cycle = k.Keys()[at].cycle;
				const size_t taps = std::find(cycle.begin(), cycle.end(), one) - cycle.begin();
				for (size_t i = 0; i <= taps; ++i) k.Handle(Press::Push);
			}
			std::cout << (ok ? "ok" : "missing") << "\n";
		} else if (op == "state") {
			std::cout << "{\"text\":\"" << Show(k.text) << "\",\"cursor\":" << k.cursor << ",\"start\":" << k.start << ",\"mode\":" << (int)k.mode << ",\"selected\":" << k.selected
				<< ",\"done\":" << k.done << ",\"asking\":" << k.asking << ",\"help\":" << k.help << ",\"listing\":" << k.listing << ",\"result\":" << (int)k.result << ",\"modes\":[";
			const auto modes = k.Modes();
			for (size_t i = 0; i < modes.size(); ++i) std::cout << (i ? "," : "") << (int)modes[i];
			std::cout << "],\"phrases\":[";
			for (size_t i = 0; i < k.phrases.size(); ++i) {
				std::cout << (i ? "," : "") << "{\"reading\":\"" << Show(k.phrases[i].reading) << "\",\"choice\":" << k.phrases[i].choice << ",\"choices\":[";
				for (size_t j = 0; j < k.phrases[i].choices.size(); ++j) std::cout << (j ? "," : "") << '"' << Show(k.phrases[i].choices[j]) << '"';
				std::cout << "]}";
			}
			std::cout << "]}\n";
		} else if (op == "places") {  // centre and size of every key
			for (const Key &key : k.Keys()) std::cout << key.x << "," << key.y << "," << key.w << "," << key.h << " ";
			std::cout << "\n";
		} else if (op == "keys") {  // every character of every page the field offers
			std::string all;
			for (Mode m : k.Modes()) {
				Keyboard page = k;
				page.mode = m;
				for (int i = 0; i < 4; ++i) {
					page.shift = i & 1;
					page.caps = i & 2;
					for (const Key &key : page.Keys()) for (const Text &entry : key.cycle) all += Show(entry);
				}
			}
			std::cout << all << "\n";
		} else if (op == "missing") {  // characters of those pages without a glyph
			Text all;
			for (Mode m : k.Modes()) {
				Keyboard page = k;
				page.mode = m;
				for (const Key &key : page.Keys()) for (const Text &entry : key.cycle) for (char16_t c : entry) if (!fonts.Has(c)) all += c;
			}
			std::cout << Show(all) << "\n";
		} else if (op == "output") {  // the title's buffer, one hex unit each
			uint32_t length;
			in >> length;
			for (char16_t c : Output(k, length)) printf("%04x ", c);
			fflush(stdout);
			std::cout << "\n";
		} else if (op == "reload") {  // through a saved state's numbers and back
			Text reading;
			const auto packed = k.Pack(reading);
			k.phrases.clear();
			k.Restore(reading, packed);
			std::cout << "ok\n";
		} else if (op == "draw") {
			int scale, frame;
			std::string path;
			in >> scale >> frame >> path;
			view.frame = (uint32_t)frame;
			canvas.Clear(scale);
			Draw(canvas, fonts, k, view);
			canvas.Save(path);
			std::cout << "{\"vertices\":" << canvas.vertices << ",\"stamps\":" << canvas.stamps << ",\"masks\":" << canvas.masks.size() << ",\"bytes\":" << canvas.bytes << "}\n";
		} else std::cout << "unknown " << op << "\n";
		std::cout.flush();
	}
}
