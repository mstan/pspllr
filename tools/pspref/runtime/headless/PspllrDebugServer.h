// SPDX-License-Identifier: GPL-3.0-only
// The debug server inside a developer build. One loopback listener carries the QA panel's review
// protocol (recomp-qa-panel, PROTOCOL.md v1) and the engine's own commands (TCP.md). The listener,
// its discovery file and its JSON reader are the shared recomp-diagnostics-core ones.
//
// Knows no title and no emulator type: the host hands in what the commands need. Everything runs
// on the thread that calls Poll, between two slices of guest time. Player builds compile none of it.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace PspllrDebug {

// What a prepared state belongs to, and what the panel shows. A state loads only where build, input
// and selection are the same.
struct Identity {
	std::string build, profile, upstream, target, input, selection, cpuPolicy;
};

struct Picture {
	int width = 0, height = 0;
};

// The picture on display, after a state load. Host memory of the pictures drawn before the state was
// written is not in the state, so the title's own memory can still hold an older one.
struct Shown {
	bool drawn = false;  // drawn since the load, and shown after that
	uint64_t at = 0;     // presented() when it was last drawn to
};

struct Host {
	Identity identity;
	std::function<uint64_t()> frame;      // vertical blanks since this process started; no state restores it
	std::function<uint64_t()> cycle;      // the guest's clock; a state restores it
	std::function<uint64_t()> presented;  // pictures the guest has shown in this process
	std::function<Shown()> shown;         // asked between a load and its first good picture
	std::function<uint64_t()> cpuDigest;  // registers of the main CPU
	std::function<bool()> scripted;       // a script still drives the pad
	std::function<void()> releaseInput;   // ends every scripted input and lets go of the pad
	std::function<void(bool)> hold;       // told when guest time stops and when it goes on
	// Writes the picture on display as the player sees it, as PNG.
	std::function<bool(const std::string &path, Picture &, std::string &error)> capture;
	// Both queue. The callback comes on this thread, when the state is in place or in its file.
	using Done = std::function<void(bool ok, const std::string &message)>;
	std::function<void(const std::string &path, Done)> loadState, saveState;
	std::function<bool()> broken;         // a failed load left the title unusable
};

struct Reply {
	bool ok = false;
	std::string data = "{}", code, message;
	static Reply Data(std::string json) { return {true, std::move(json), "", ""}; }
	static Reply Error(std::string code, std::string message) { return {false, "{}", std::move(code), std::move(message)}; }
};

enum class Next { Run, Hold, Quit };

class Server {
public:
	// Without RECOMP_REVIEW_ENDPOINT_FILE: null, no error, no socket, no file. With it a failure is
	// an error and the session must not go on as if somebody were listening.
	static std::unique_ptr<Server> Open(Host host, std::string &error);
	~Server();

	// A further TCP.md command. The handler gets the whole request; recomp_review_json_string and
	// recomp_review_json_uint64 read its top-level members. False for a name that is taken.
	using Handler = std::function<Reply(const char *request)>;
	bool Register(const std::string &name, Handler handler);

	// Between two slices of guest time, after the state queue ran. Hold: run nothing, call again soon.
	Next Poll();

	struct Impl;

private:
	explicit Server(std::unique_ptr<Impl> impl);
	std::unique_ptr<Impl> impl_;
};

// A value of the review environment as UTF-8. 1 is set, 0 absent or empty, -1 unreadable.
int Environment(const char *name, std::string &value);
std::string Quote(const std::string &text);

// Controller ids of --review-controllers and RECOMP_REVIEW_CONTROLLER:
// "keyboard", "xinput:0" to "xinput:3", "sdl:<GUID>|<device path>".
struct Controller {
	enum Kind { Keyboard, XInput, SDLDevice } kind = Keyboard;  // SDL is a macro of the Linux build.
	int slot = 0;
	std::string guid, path;
};
bool ParseController(const std::string &id, Controller &out);
// (id, name) pairs as the panel's JSON list; a second device with a known id is left out.
std::string ControllersJSON(const std::vector<std::pair<std::string, std::string>> &devices);

}  // namespace PspllrDebug
