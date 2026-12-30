// SPDX-License-Identifier: GPL-3.0-only
// Runs the shipped archive view without the emulator, for pspllr_archive_test.py: an archive and
// its packs as arguments, commands on stdin, answers on stdout. "-" stands for no pack.
#include "Core/PspllrArchive.h"
#include "recomp_mod/sha256.h"
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

using namespace PspllrArchive;

static Bytes Load(const std::string &path) {
	std::ifstream file(path, std::ios::binary);
	return Bytes(std::istreambuf_iterator<char>(file), {});
}
static void Save(const std::string &path, const Bytes &data) {
	std::ofstream(path, std::ios::binary).write((const char *)data.data(), (std::streamsize)data.size());
}
static size_t Copy(const Bytes &from, uint64_t at, uint8_t *out, size_t size) {
	if (at >= from.size()) return 0;
	size = std::min(size, from.size() - (size_t)at);
	std::memcpy(out, from.data() + at, size);
	return size;
}
static Digest Hash(const uint8_t *data, size_t size) {
	Digest out;
	rmod_sha256_compute(data, size, out.data());
	return out;
}

int main(int count, char **arguments) {
	if (count < 3) return 2;
	Bytes disc = Load(arguments[1]), copy;
	size_t discReads = 0;
	const Reader source = [&](uint64_t at, uint8_t *out, size_t size) {
		++discReads;
		return Copy(disc, at, out, size);
	};
	std::unique_ptr<View> view;
	try {
		std::vector<std::shared_ptr<const Pack>> packs;
		for (int i = 2; i < count; ++i) packs.push_back(std::make_shared<const Pack>(Load(arguments[i])));
		view = std::make_unique<View>(source, disc.size(), packs, Hash);
	} catch (const Error &error) {
		std::cout << "refused " << error.what() << '\n';
		return 0;
	}
	std::cout << "view " << view->baseSize << ' ' << view->size << ' ' << view->edited << '\n';
	for (const auto &fault : view->faults) std::cout << "fault " << fault.first << '\t' << fault.second << '\n';
	Counters counters;
	const auto under = [&](Bytes &file) {
		return Under{[&](uint64_t at, uint8_t *out, size_t size) { return Copy(file, at, out, size); },
			[&](uint64_t at, const uint8_t *data, size_t size) {
				if (file.size() < at + size) file.resize((size_t)at + size);
				std::memcpy(file.data() + at, data, size);
				return size;
			},
			[&] { return (uint64_t)file.size(); }};
	};
	for (std::string line; std::getline(std::cin, line);) {
		std::istringstream words(line);
		std::string command, path;
		uint64_t at = 0, size = 0, step = 0;
		words >> command;
		try {
			if (command == "read") { // from the disc or the copy, as hex
				words >> path >> at >> size;
				Bytes &file = path == "copy" ? copy : disc, out((size_t)size, 0xa5);
				const size_t got = ReadFile(*view, under(file), source, at, out.data(), out.size());
				std::cout << "read " << got << ' ';
				for (size_t i = 0; i < got; ++i) std::printf("%02x", out[i]);
				std::fflush(stdout);
				std::cout << std::endl;
			} else if (command == "dump") { // everything a title sees, read in steps
				std::string to;
				words >> path >> step >> to;
				Bytes &file = path == "copy" ? copy : disc, out, part((size_t)step);
				while (const size_t got = ReadFile(*view, under(file), source, out.size(), part.data(), part.size()))
					out.insert(out.end(), part.begin(), part.begin() + got);
				Save(to, out);
				std::cout << "dump " << out.size() << ' ' << SeenSize(*view, file.size()) << std::endl;
			} else if (command == "install") { // the way a title copies its archive to the memory stick
				words >> step;
				copy.clear();
				Bytes part((size_t)step);
				uint64_t done = 0;
				while (const size_t got = ReadFile(*view, under(disc), source, done, part.data(), part.size())) {
					if (WriteCopy(*view, under(copy), done, part.data(), got, counters) != got) break;
					done += got;
				}
				std::cout << "install " << done << ' ' << copy.size() << ' ' << (copy == disc) << ' ' << counters.restored << ' ' << counters.dropped << std::endl;
			} else if (command == "write") { // one byte of the title's own into the copy
				words >> at >> size;
				const uint8_t byte = (uint8_t)size;
				const size_t wrote = WriteCopy(*view, under(copy), at, &byte, 1, counters);
				std::cout << "write " << wrote << ' ' << copy.size() << std::endl;
			} else if (command == "damage") { // the disc goes bad after the view was made
				words >> at;
				disc.at((size_t)at) ^= 1;
				std::cout << "damage" << std::endl;
			} else if (command == "reads") {
				std::cout << "reads " << discReads << std::endl;
			} else
				return 2;
		} catch (const Error &error) {
			std::cout << "error " << error.what() << std::endl;
		}
	}
	return 0;
}
