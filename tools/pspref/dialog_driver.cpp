// Copyright (c) 2026 PSPLLR contributors.
// SPDX-License-Identifier: GPL-2.0-or-later
// Runs the save-data, message and other system dialogs without the emulator, for dialog_test.py: commands on
// stdin, answers on stdout.
#include "dialog_canvas.h"
#include "PspllrMessage.h"
#include "PspllrSave.h"
#include "PspllrSystem.h"
using namespace PspllrSave;

int main(int argc, char **argv) {
	if (argc != 2) return 2;
	const std::string assets = std::string(argv[1]) + "/";
	Fonts fonts;
	if (!fonts.Load(Read<std::vector<uint8_t>>(assets + "BIZUDPGothic-Bold.ttf"), Read<std::vector<uint8_t>>(assets + "NanumGothic-Bold.ttf"))) return 3;
	State state;
	View view;
	PspllrMessage::View message;
	PspllrSystem::View system;
	Software canvas;
	std::map<std::string, Software::Painting> pictures;
	uint32_t behind = 0xFF000000;
	std::string line;
	while (std::getline(std::cin, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		std::istringstream in(line);
		std::string op, rest;
		in >> op;
		auto tail = [&] { std::getline(in >> std::ws, rest); return Wide(rest); };
		auto answer = [&](const Text &text) { std::cout << Show(text) << "\n"; };
		bool ok = true;
		if (op == "step") {  // screen selected yes | enter back left right | mode count exists
			State s;
			int screen;
			Buttons b;
			Facts f;
			in >> screen >> s.selected >> s.yes >> b.enter >> b.back >> b.left >> b.right >> f.mode >> f.count >> f.exists;
			s.screen = (Screen)screen;
			const Outcome o = Step(s, b, f);
			std::cout << "[" << (int)s.screen << "," << s.selected << "," << s.yes << "," << o.start << "," << o.finish << "," << (o.hasResult ? (int64_t)o.result : -1) << "," << o.keep << "]\n";
			ok = false;
		} else if (op == "reason") { uint32_t code; in >> std::hex >> code; std::cout << (int)ReasonFor(code) << "\n"; ok = false; }
		else if (op == "date") { Date d; int order; bool half; in >> d.year >> d.month >> d.day >> d.hour >> d.minute >> order >> half; answer(DateText(d, order, half)); ok = false; }
		else if (op == "words") { int language; in >> language; Text all; for (const Text &t : AllWords(language)) all += t + u"\t"; answer(all); ok = false; }
		else if (op == "system-words") { int language; in >> language; Text all; for (const Text &t : PspllrSystem::AllWords(language)) all += t + u"\t"; answer(all); ok = false; }
		else if (op == "error") { uint32_t code; int language; in >> std::hex >> code >> std::dec >> language; answer(PspllrMessage::ErrorText(code, language)); ok = false; }
		else if (op == "missing") {  // characters without a glyph
			int language;
			in >> language;
			Text all;
			for (const Text &t : AllWords(language)) for (char16_t c : t) if (c != u'\n' && !fonts.Has(c)) all += c;
			for (const Text &t : PspllrSystem::AllWords(language)) for (char16_t c : t) if (c != u'\n' && !fonts.Has(c)) all += c;
			for (char16_t c : PspllrMessage::ErrorText(0, language)) if (c != u'\n' && !fonts.Has(c)) all += c;
			answer(all);
			ok = false;
		} else if (op == "width") { float size; in >> size; std::cout << fonts.Width(tail(), size) << "\n"; ok = false; }
		else if (op == "language") { in >> view.language; message.language = system.language = view.language; }
		else if (op == "cross") { in >> view.crossConfirms; message.crossConfirms = system.crossConfirms = view.crossConfirms; }
		else if (op == "fade") { in >> view.fade; message.fade = system.fade = view.fade; }
		else if (op == "behind") in >> std::hex >> behind;
		else if (op == "after") in >> canvas.after;
		else if (op == "at") { int screen; in >> screen >> state.selected >> state.yes; state.screen = (Screen)screen; }
		else if (op == "slots") {  // a picture's path, or empty, new, broken
			std::string name;
			view.slots.clear();
			while (in >> name) {
				Slot slot;
				slot.empty = name == "empty";
				slot.damaged = name == "broken";
				if (!slot.empty && !slot.damaged && name != "new") {
					Software::Painting &m = pictures[name];
					if (m.rgb.empty()) {
						std::ifstream file(name, std::ios::binary);
						std::string magic;
						int depth;
						file >> magic >> m.w >> m.h >> depth;
						file.get();
						m.rgb.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
						if (magic != "P6" || m.rgb.size() != (size_t)m.w * m.h * 3) return 4;
					}
					slot.picture = &m;
					slot.w = m.w;
					slot.h = m.h;
				}
				view.slots.push_back(slot);
			}
		} else if (op == "title") view.title = tail();
		else if (op == "save-title") view.saveTitle = tail();
		else if (op == "detail") view.detail = tail();
		else if (op == "time") in >> view.date.year >> view.date.month >> view.date.day >> view.date.hour >> view.date.minute >> view.dateOrder >> view.twelveHours;
		else if (op == "size") in >> view.kilobytes;
		else if (op == "why") { int reason; in >> reason; view.reason = (Reason)reason; }
		else if (op == "ask") { in >> message.yesNo >> message.ok >> message.yes >> message.enter >> message.back >> message.first; }
		else if (op == "names") { const Text both = tail(); const size_t cut = both.find(u'\n'); message.enterName = both.substr(0, cut); message.backName = cut == Text::npos ? u"" : both.substr(cut + 1); }
		else if (op == "message") message.text = tail();
		else if (op == "system") { int screen; in >> screen >> system.channel >> system.leave >> system.opens >> system.percent >> system.first >> std::hex >> system.code >> std::dec; system.screen = (PspllrSystem::Screen)screen; }
		else if (op == "connection") system.connection = tail();
		else if (op == "ssid") system.ssid = tail();
		else if (op == "page") system.page = tail();
		else if (op == "system-scroll") { std::cout << PspllrSystem::LastFirst(fonts, system) << "\n"; ok = false; }
		else if (op == "scroll") { std::cout << PspllrMessage::LastFirst(fonts, message.text) << "\n"; ok = false; }
		else if (op == "draw" || op == "draw-message" || op == "draw-system") {
			int scale;
			std::string path;
			in >> scale >> view.frame >> path;
			canvas.Clear(scale);
			for (size_t i = 0; i < canvas.rgb.size(); ++i) canvas.rgb[i] = (float)(behind >> 8 * (i % 3) & 255);
			if (op == "draw") Draw(canvas, fonts, state, view);
			else if (op == "draw-message") PspllrMessage::Draw(canvas, fonts, message);
			else { system.frame = view.frame; PspllrSystem::Draw(canvas, fonts, system); }
			canvas.Save(path);
			std::cout << "{\"vertices\":" << canvas.vertices << ",\"stamps\":" << canvas.stamps << ",\"masks\":" << canvas.masks.size() << ",\"bytes\":" << canvas.bytes << "}\n";
			ok = false;
		} else { std::cout << "unknown " << op << "\n"; ok = false; }
		if (ok) std::cout << "ok\n";
		std::cout.flush();
	}
}
