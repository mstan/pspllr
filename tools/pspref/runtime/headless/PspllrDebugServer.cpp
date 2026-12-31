// SPDX-License-Identifier: GPL-3.0-only
#if !PSPLLR_REVIEW
#error "The debug server belongs to developer builds only"
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define RECOMP_DIAGNOSTICS_REVIEW_DEV 1

#include "diagnostics_server.h"

// The shared listener gives one handler to its transport and answers only the panel's commands.
// It has no hook for an engine's own commands yet, so its source is compiled here with that one
// registration sent through the engine. Nothing in the shared source is changed or repeated.
static bool RouteThroughEngine(DiagServer *transport, DiagCommand panel, void *panelUser);
#define diag_server_raw_handler RouteThroughEngine
#include "../src/review_server.cpp"  // found from the shared core's include folder
#undef diag_server_raw_handler

#include "headless/PspllrDebugServer.h"
#include "recomp_mod/sha256.h"

#include <array>
#include <set>

namespace PspllrDebug {
namespace {

const char *const kPanel[] = {"hello", "status", "prepare", "pause", "resume", "capture", "quit"};
constexpr const char *kStateSchema = "pspllr.prepared-state.v1";
constexpr uint64_t kBlanks = 60;  // How long a loaded scene may take to draw itself.
constexpr unsigned kClients = 4;  // The panel and a tool beside it.
constexpr size_t kRing = 16384, kRows = 1024;

bool IsPanel(const std::string &name) {
	for (const char *panel : kPanel) if (name == panel) return true;
	return false;
}

bool Absolute(const std::string &path) { return std::filesystem::u8path(path).is_absolute(); }
std::string IdentityPath(const std::string &state) { return state + ".json"; }

bool Digest(const std::string &path, std::string &hex, uint64_t &bytes) {
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
	if (!file) return false;
	rmod_sha256_state hash;
	rmod_sha256_init(&hash);
	std::vector<char> block(1 << 20);
	bytes = 0;
	while (file) {
		file.read(block.data(), (std::streamsize)block.size());
		rmod_sha256_update(&hash, reinterpret_cast<const uint8_t *>(block.data()), (size_t)file.gcount());
		bytes += (uint64_t)file.gcount();
	}
	if (!file.eof()) return false;
	uint8_t out[32];
	rmod_sha256_final(&hash, out);
	hex.clear();
	for (uint8_t value : out) { hex += "0123456789abcdef"[value >> 4]; hex += "0123456789abcdef"[value & 15]; }
	return true;
}

std::string Number(uint64_t value) { return std::to_string(value); }

struct FrameRow {
	uint64_t cycle, frame, presented, digest;
};

}  // namespace

struct Server::Impl {
	Host host;
	std::string build;
	RecompReviewServer *review = nullptr;
	DiagCommand panel = nullptr;
	void *panelUser = nullptr;
	std::map<std::string, Handler> commands;

	bool held = false, ready = false, waiting = false, ran = false, quit = false;
	bool loading = false, settling = false, drew = false;
	uint64_t settleFrame = 0, drewAt = 0;
	std::string scene = "none";

	// The last state operation, for state_status.
	struct Operation {
		std::string name = "none", state = "idle", path, scene, message, sha256;
		uint64_t frame = 0, cycle = 0;  // Where the state stands; of a scheduled one, the frame to come.
	} operation;
	bool captureNext = false;

	std::vector<FrameRow> ring;
	uint64_t recorded = 0;

	~Impl() { recomp_review_destroy(review); }

	bool Preparing() const { return loading || settling; }
	bool Saving() const { return operation.name == "save" && (operation.state == "scheduled" || operation.state == "pending"); }
	void Hold(bool value) {
		if (held == value) return;
		held = value;
		host.hold(value);
	}

	// ---- The panel's side

	void Status(RecompReviewStatus *out) {
		out->phase = Preparing() ? "preparing" : waiting ? "starting" : !held ? "running" : ready ? "ready" : "paused";
		out->scene = scene.c_str();
		out->scripted_input = settling || host.scripted();
		out->paused = held;
		out->frame = host.frame();
	}

	std::string Prepare(const char *arguments) {
		if (Preparing()) return "a scene is still being prepared";
		if (Saving()) return "a state is still to be written";
		const std::string text(arguments);
		const Json request = Reader(text).parse();
		for (const auto &member : request.members)
			if (member.first != "state" && member.first != "states" && member.first != "scene") return "unknown prepare setting: " + member.first;
		const bool named = request.members.count("scene") != 0;
		const std::string wanted = named ? request.get("scene").string() : "";
		// "states" holds the same scene once per selection, because the selection is the player's to change
		// in the launcher: the one that was made with the selection of this run is taken.
		const bool several = request.members.count("states") != 0;
		if (several && request.members.count("state")) return "prepare takes state or states, not both";
		if (!several && !request.members.count("state")) {
			if (named) return "prepare.scene needs prepare.state";
			if (ran) return "a fresh start needs a restart: the title has already run";
			waiting = false;
			ready = true;
			scene = "cold_start";
			Hold(true);
			return "";
		}
		std::string path;
		if (several) {
			const Json &states = request.get("states");
			if (states.kind != '[' || states.items.empty() || states.items.size() > 16) return "prepare.states must be a list of 1 to 16 paths";
			for (const Json &item : states.items)
				if (!Absolute(item.string())) return "prepare.states must hold absolute paths";
			for (const Json &item : states.items)
				if (path.empty() && Selection(item.string()) == host.identity.selection) path = item.string();
			// None fits: the check of the first says what is wrong with it.
			if (path.empty()) path = states.items[0].string();
		} else {
			path = request.get("state").string();
			if (!Absolute(path)) return "prepare.state must be an absolute path";
		}
		Operation next;
		next.name = "load";
		next.state = "pending";
		next.path = path;
		const std::string refused = Check(path, named ? &wanted : nullptr, next);
		if (!refused.empty()) return refused;
		operation = next;
		waiting = ready = false;
		loading = true;
		scene = "pending";
		Hold(true);
		host.loadState(path, [this](bool ok, const std::string &message) { Loaded(ok, message); });
		return "";
	}

	// The selection a state was made with; empty when its identity file cannot be read.
	static std::string Selection(const std::string &path) {
		std::ifstream file(std::filesystem::u8path(IdentityPath(path)), std::ios::binary);
		std::string text((size_t)65537, '\0');
		if (!file) return "";
		file.read(&text[0], (std::streamsize)text.size());
		text.resize((size_t)file.gcount());
		try {
			return text.size() > 65536 ? "" : Reader(text).parse().get("selection").string();
		} catch (const std::exception &) {
			return "";
		}
	}

	// Everything that can be known before the title is touched.
	std::string Check(const std::string &path, const std::string *wanted, Operation &out) {
		std::ifstream file(std::filesystem::u8path(IdentityPath(path)), std::ios::binary);
		if (!file) return "the state has no identity file: " + IdentityPath(path);
		std::string text((size_t)65537, '\0');
		file.read(&text[0], (std::streamsize)text.size());
		text.resize((size_t)file.gcount());
		if (text.size() > 65536) return "the state's identity file is too long";
		try {
			const Json known = Reader(text).parse();
			if (known.get("schema").string() != kStateSchema) return "the state's identity file has another schema";
			const std::pair<const char *, const std::string *> same[] = {
				{"build", &host.identity.build}, {"input", &host.identity.input}, {"selection", &host.identity.selection}};
			for (const auto &item : same)
				if (known.get(item.first).string() != *item.second) return std::string("the state belongs to another ") + item.first;
			out.scene = known.get("scene").string();
			if (wanted && *wanted != out.scene) return "the state holds the scene " + Quote(out.scene);
			uint64_t bytes = 0;
			if (recomp_review_json_uint64(text.c_str(), "frame", &out.frame) != 1 ||
				recomp_review_json_uint64(text.c_str(), "cycle", &out.cycle) != 1) return "the state's identity file is incomplete";
			if (!Digest(path, out.sha256, bytes)) return "the state cannot be read";
			if (out.sha256 != known.get("sha256").string()) return "the state is not the file its identity describes";
		} catch (const std::exception &error) {
			return std::string("the state's identity file is invalid: ") + error.what();
		}
		return "";
	}

	void Loaded(bool ok, const std::string &message) {
		loading = false;
		operation.message = message;
		operation.state = ok ? "done" : "failed";
		if (!ok) {
			scene = "failed";
			std::fprintf(stderr, "PSPLLR review: the state did not load: %s\n", message.c_str());
			return;
		}
		// Nothing of the restored scene is on the screen yet. Let the title draw it, with nobody at
		// the pad, and stop again.
		settling = true;
		drew = false;
		settleFrame = host.frame();
		Hold(false);
	}

	// The scene is back when the display shows a picture whose drawing began after the load. The first
	// one drawn since then may have been half done when the state was written. One that was drawn to
	// after that first one was shown is whole.
	void Settle() {
		if (!settling) return;
		const Shown shown = host.shown();
		bool whole = false;
		if (shown.drawn && !drew) {
			drew = true;
			drewAt = host.presented();
		} else if (shown.drawn) {
			whole = shown.at >= drewAt;
		}
		if (!whole && host.frame() - settleFrame < kBlanks) return;
		settling = false;
		ready = whole;
		scene = whole ? "restored" : "failed";
		if (!whole) {
			operation.state = "failed";
			operation.message = "no fresh picture within " + Number(kBlanks) + " vblanks";
			std::fprintf(stderr, "PSPLLR review: the state loaded, but %s\n", operation.message.c_str());
		}
		Hold(true);
	}

	static bool Refuse(const std::string &reason, char *error, size_t size) {
		std::snprintf(error, size, "%s", reason.c_str());
		return reason.empty();
	}

	std::string Pause() {
		if (Preparing()) return "a scene is still being prepared";
		Hold(true);
		return "";
	}
	std::string Resume() {
		if (Preparing()) return "a scene is still being prepared";
		if (host.broken()) return "the title was lost in a failed load; restart it";
		host.releaseInput();
		waiting = ready = false;
		Hold(false);
		return "";
	}

	bool Capture(const std::string &path, Picture &picture, std::string &error) {
		if (!Absolute(path)) { error = "the picture needs an absolute path"; return false; }
		if (std::filesystem::u8path(path).extension() != ".png") { error = "the picture needs a .png path"; return false; }
		return host.capture(path, picture, error);
	}

	// ---- The engine's own commands

	static std::string Text(const char *request, const char *key, size_t limit, bool &ok) {
		std::vector<char> value(limit + 1);
		ok = recomp_review_json_string(request, key, value.data(), value.size()) == 1 && value[0];
		return value.data();
	}

	Reply SaveState(const char *request) {
		bool hasPath, hasScene;
		const std::string path = Text(request, "path", 32767, hasPath), name = Text(request, "scene", 128, hasScene);
		if (!hasPath || !hasScene || !Absolute(path)) return Reply::Error("invalid_argument", "path (absolute) and scene are required");
		if (Preparing() || Saving()) return Reply::Error("busy", "another state operation is not finished");
		if (host.broken()) return Reply::Error("unavailable", "the title was lost in a failed load; restart it");
		uint64_t frame = host.frame();
		const int later = recomp_review_json_uint64(request, "at_frame", &frame);
		if (later < 0 || frame < host.frame()) return Reply::Error("invalid_argument", "at_frame is a frame still to come");
		std::error_code error;
		for (const std::string &file : {path, IdentityPath(path)})
			if (std::filesystem::exists(std::filesystem::u8path(file), error) || error) return Reply::Error("exists", "will not replace " + file);
		operation = {};
		operation.name = "save";
		operation.state = "scheduled";
		operation.path = path;
		operation.scene = name;
		operation.frame = frame;
		SaveWhenDue();
		return StateStatus();
	}

	void SaveWhenDue() {
		if (operation.state != "scheduled" || host.frame() < operation.frame) return;
		operation.state = "pending";
		captureNext = true;
		host.saveState(operation.path, [this](bool ok, const std::string &message) { Saved(ok, message); });
	}

	// The queue took the state since the last turn, and no guest instruction ran after that: the
	// clocks still show its moment. Its file can be finished in the same turn or in a later one.
	void Stamp() {
		if (!captureNext) return;
		captureNext = false;
		operation.frame = host.frame();
		operation.cycle = host.cycle();
	}

	void Saved(bool ok, const std::string &message) {
		Stamp();
		operation.message = message;
		uint64_t bytes = 0;
		if (ok && !Digest(operation.path, operation.sha256, bytes)) { ok = false; operation.message = "the written state cannot be read"; }
		if (ok) {
			const std::string text = std::string("{\"schema\":") + Quote(kStateSchema) + ",\"build\":" + Quote(host.identity.build) +
				",\"input\":" + Quote(host.identity.input) + ",\"selection\":" + Quote(host.identity.selection) +
				",\"scene\":" + Quote(operation.scene) + ",\"frame\":" + Number(operation.frame) + ",\"cycle\":" + Number(operation.cycle) +
				",\"bytes\":" + Number(bytes) + ",\"sha256\":" + Quote(operation.sha256) + "}\n";
			const auto target = std::filesystem::u8path(IdentityPath(operation.path));
			auto temporary = target;
			temporary += ".tmp";
			std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
			file << text;
			file.close();
			std::error_code error;
			if (file) std::filesystem::rename(temporary, target, error);
			if (!file || error) { ok = false; operation.message = "the state's identity file cannot be written"; }
		}
		operation.state = ok ? "done" : "failed";
		if (!ok) std::fprintf(stderr, "PSPLLR review: the state was not saved: %s\n", operation.message.c_str());
	}

	Reply StateStatus() const {
		return Reply::Data("{\"operation\":" + Quote(operation.name) + ",\"state\":" + Quote(operation.state) + ",\"path\":" + Quote(operation.path) +
			",\"scene\":" + Quote(operation.scene) + ",\"frame\":" + Number(operation.frame) + ",\"cycle\":" + Number(operation.cycle) +
			",\"sha256\":" + Quote(operation.sha256) + ",\"message\":" + Quote(operation.message) + "}");
	}

	void Record() {
		const FrameRow row = {host.cycle(), host.frame(), host.presented(), host.cpuDigest()};
		if (ring.size() < kRing) ring.push_back(row); else ring[recorded % kRing] = row;
		++recorded;
	}

	Reply FrameRing(const char *request) const {
		const uint64_t oldest = recorded - ring.size();
		uint64_t start = 0, end = recorded, limit = 256;
		const int hasStart = recomp_review_json_uint64(request, "sequence_start", &start);
		if (hasStart < 0 || recomp_review_json_uint64(request, "sequence_end", &end) < 0 ||
			recomp_review_json_uint64(request, "limit", &limit) < 0 || !limit || limit > kRows)
			return Reply::Error("invalid_argument", "sequence_start, sequence_end and limit (1 to 1024) are integers");
		std::string data = "{\"first\":" + Number(oldest) + ",\"next\":" + Number(recorded) + ",\"capacity\":" + Number(kRing) +
			",\"dropped\":" + Number(oldest) + ",\"columns\":[\"sequence\",\"cycle\",\"frame\",\"presented\",\"cpu\"]";
		if (hasStart) {
			end = end < recorded ? end : recorded;
			data += std::string(",\"before_retention\":") + (start < oldest ? "true" : "false");
			start = start < oldest ? oldest : start;
			const uint64_t stop = start < end && end - start > limit ? start + limit : end;
			data += std::string(",\"truncated\":") + (stop < end ? "true" : "false") + ",\"rows\":[";
			for (uint64_t i = start; i < stop; ++i) {
				const FrameRow &row = ring[i % kRing];
				char digest[17];
				std::snprintf(digest, sizeof digest, "%016llx", (unsigned long long)row.digest);
				data += (i == start ? "[" : ",[") + Number(i) + "," + Number(row.cycle) + "," + Number(row.frame) + "," + Number(row.presented) + ",\"" + digest + "\"]";
			}
			data += "]";
		}
		return Reply::Data(data + "}");
	}

	void OwnCommands() {
		commands["ping"] = [](const char *) { return Reply::Data("{\"server\":\"pspllr\",\"version\":1}"); };
		commands["capabilities"] = [this](const char *) {
			std::set<std::string> names(std::begin(kPanel), std::end(kPanel));
			for (const auto &command : commands) names.insert(command.first);
			std::string list;
			for (const std::string &name : names) list += (list.empty() ? "" : ",") + Quote(name);
			return Reply::Data("{\"protocols\":{\"review\":1,\"tcp\":1},\"commands\":[" + list + "]}");
		};
		commands["runtime_identity"] = [this](const char *) { return Reply::Data(build); };
		commands["screenshot"] = [this](const char *request) {
			bool ok;
			const std::string path = Text(request, "path", 32767, ok);
			if (!ok) return Reply::Error("invalid_argument", "path is required");
			Picture picture;
			std::string error;
			if (!Capture(path, picture, error)) return Reply::Error("unavailable", error);
			return Reply::Data("{\"path\":" + Quote(path) + ",\"width\":" + Number((uint64_t)picture.width) + ",\"height\":" + Number((uint64_t)picture.height) +
				",\"format\":\"png\",\"frame\":" + Number(host.frame()) + ",\"cycle\":" + Number(host.cycle()) + "}");
		};
		commands["save_state"] = [this](const char *request) { return SaveState(request); };
		commands["state_status"] = [this](const char *) { return StateStatus(); };
		commands["frame_ring"] = [this](const char *request) { return FrameRing(request); };
	}

	// ---- One request

	static void Dispatch(void *user, DiagServer *server, const char *line) {
		auto &self = *static_cast<Impl *>(user);
		std::string id, name, panelLine(line);
		bool integer = false, arguments = false;
		try {
			const Json request = Reader(panelLine).parse();
			name = request.get("cmd").string();
			arguments = request.members.count("args") != 0;
			const Json &number = request.get("id");
			id = number.text;
			integer = number.kind == 'N' && id.find_first_not_of("-0123456789") == std::string::npos;
		} catch (const std::exception &) {
			self.panel(self.panelUser, server, line);  // The shared reader names the fault.
			return;
		}
		const auto command = self.commands.find(name);
		if (command == self.commands.end() && (arguments || IsPanel(name))) {
			// TCP.md's requests carry no args member, and quit belongs to both documents.
			if (!arguments) panelLine.insert(panelLine.find_last_of('}'), ",\"args\":{}");
			self.panel(self.panelUser, server, panelLine.c_str());
			return;
		}
		Reply reply;
		if (!integer) {
			id = "null";
			reply = Reply::Error("invalid_request", "id must be an integer");
		} else if (command == self.commands.end()) {
			reply = Reply::Error("unknown_command", "this build has no command " + Quote(name));
		} else {
			try { reply = command->second(line); }
			catch (const std::exception &error) { reply = Reply::Error("internal_error", error.what()); }
		}
		diag_server_reply(server, ("{\"id\":" + id + (reply.ok ? ",\"ok\":true,\"data\":" + reply.data
			: ",\"ok\":false,\"error\":{\"code\":" + Quote(reply.code) + ",\"message\":" + Quote(reply.message) + "}") + "}").c_str());
	}
};

namespace {
Server::Impl *opening = nullptr;

std::string BuildJSON(const Identity &identity) {
	return "{\"build\":" + Quote(identity.build) + ",\"profile\":" + Quote(identity.profile) + ",\"upstream\":" + Quote(identity.upstream) +
		",\"target\":" + Quote(identity.target) + ",\"input\":" + Quote(identity.input) + ",\"selection\":" + Quote(identity.selection) +
		",\"cpu_policy\":" + Quote(identity.cpuPolicy) + "}";
}
}  // namespace

Server::Server(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Server::~Server() = default;

std::unique_ptr<Server> Server::Open(Host host, std::string &error) {
	error.clear();
	std::string value;
	const int wanted = Environment("RECOMP_REVIEW_ENDPOINT_FILE", value);
	if (!wanted) return nullptr;
	auto impl = std::make_unique<Impl>();
	impl->host = std::move(host);
	impl->build = BuildJSON(impl->host.identity);
	impl->OwnCommands();

	// The case tells whether a scene will be asked for, and whether it can be put back in place.
	bool state = false;
	try {
		const int known = Environment("RECOMP_REVIEW_CASE", value);
		if (wanted < 0 || known < 0) throw std::runtime_error("the review environment cannot be read");
		if (known) {
			const Json request = Reader(value).parse();
			const auto kind = request.members.find("kind");
			impl->waiting = kind == request.members.end() || kind->second.string() == "gameplay";
			state = impl->waiting && (request.get("args").members.count("state") != 0 || request.get("args").members.count("states") != 0);
		}
	} catch (const std::exception &fault) {
		error = std::string("review case: ") + fault.what();
		return nullptr;
	}

	RecompReviewConfig config{};
	config.engine = "pspllr";
	config.build_json = impl->build.c_str();
	config.prepare = "in_process";
	config.restart = state ? "reprepare" : "relaunch_owner_play";
	config.user = impl.get();
	config.status = [](void *user, RecompReviewStatus *out) { static_cast<Impl *>(user)->Status(out); };
	config.prepare_case = [](void *user, const char *, const char *, const char *arguments, char *out, size_t size) {
		auto &self = *static_cast<Impl *>(user);
		const std::string refused = self.Prepare(arguments);
		if (!refused.empty()) self.waiting = false;  // Stays paused, no longer about to be prepared.
		return Impl::Refuse(refused, out, size);
	};
	config.pause = [](void *user, char *out, size_t size) { return Impl::Refuse(static_cast<Impl *>(user)->Pause(), out, size); };
	config.resume = [](void *user, char *out, size_t size) { return Impl::Refuse(static_cast<Impl *>(user)->Resume(), out, size); };
	config.capture_png = [](void *user, const char *path, const char *, char *out, size_t size) {
		Picture picture;
		std::string fault;
		const bool ok = static_cast<Impl *>(user)->Capture(path, picture, fault);
		if (!ok) Impl::Refuse(fault.empty() ? "the picture could not be written" : fault, out, size);
		return ok;
	};
	config.request_quit = [](void *user) { static_cast<Impl *>(user)->quit = true; };
	char fault[1024];
	opening = impl.get();
	impl->review = recomp_review_create_from_env(&config, fault, sizeof fault);
	opening = nullptr;
	if (!impl->review) {
		error = fault;
		return nullptr;
	}
	if (impl->waiting) impl->Hold(true);
	return std::unique_ptr<Server>(new Server(std::move(impl)));
}

bool Server::Register(const std::string &name, Handler handler) {
	return !name.empty() && handler && !IsPanel(name) && impl_->commands.emplace(name, std::move(handler)).second;
}

Next Server::Poll() {
	Impl &self = *impl_;
	self.Stamp();
	self.Settle();
	self.SaveWhenDue();
	recomp_review_poll(self.review);
	if (self.quit) return Next::Quit;
	if (self.held) return Next::Hold;
	if (self.settling) self.host.releaseInput();
	self.ran = true;
	self.Record();
	return Next::Run;
}

int Environment(const char *name, std::string &value) {
	std::vector<char> text(262145);
	const int found = recomp_review_environment(name, text.data(), text.size());
	value = found == 1 ? text.data() : "";
	return found;
}

std::string Quote(const std::string &text) { return quote(text); }

bool ParseController(const std::string &id, Controller &out) {
	Controller found;
	if (id == "keyboard") {
		found.kind = Controller::Keyboard;
	} else if (id.size() == 8 && !id.compare(0, 7, "xinput:") && id[7] >= '0' && id[7] <= '3') {
		found.kind = Controller::XInput;
		found.slot = id[7] - '0';
	} else if (!id.compare(0, 4, "sdl:")) {
		const size_t bar = id.find('|');
		if (bar == std::string::npos || bar == 4 || bar + 1 == id.size()) return false;
		found.kind = Controller::SDLDevice;
		found.guid = id.substr(4, bar - 4);
		found.path = id.substr(bar + 1);
	} else {
		return false;
	}
	out = found;
	return true;
}

std::string ControllersJSON(const std::vector<std::pair<std::string, std::string>> &devices) {
	std::set<std::string> known;
	std::string list;
	for (const auto &device : devices) {
		Controller parsed;
		if (!ParseController(device.first, parsed) || !known.insert(device.first).second) continue;
		list += (list.empty() ? "" : ",") + std::string("{\"id\":") + Quote(device.first) + ",\"name\":" +
			Quote(device.second.find_first_not_of(" \t") == std::string::npos ? "Controller" : device.second) + "}";
	}
	return "[" + list + "]";
}

}  // namespace PspllrDebug

static bool RouteThroughEngine(DiagServer *transport, DiagCommand panel, void *panelUser) {
	auto &impl = *PspllrDebug::opening;
	impl.panel = panel;
	impl.panelUser = panelUser;
	return diag_server_client_limit(transport, PspllrDebug::kClients) &&
		diag_server_raw_handler(transport, PspllrDebug::Server::Impl::Dispatch, &impl);
}
