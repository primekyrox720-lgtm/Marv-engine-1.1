// Point d'entree Android (NativeActivity + android_native_app_glue)
#include "../engine/FileSystem.h"
#include "Game.h"
#include <android/log.h>
#include <android_native_app_glue.h>
#include <chrono>
#include "../editor/EditorScene.h"
#include <jni.h>
#include <mutex>
#include <regex>
#include <string>
#include <vector>


struct AppState {
    Game game;
    bool hasWindow = false;
    bool focused = false;
    marv::editor::EditorScene editorScene;
    struct RemoteCommand { std::string id, type, payload; };
    struct RemoteResult { std::string json; };
    std::mutex remoteMutex;
    std::vector<RemoteCommand> remoteCommands;
    std::vector<RemoteResult> remoteResults;
};

static AppState* gAppState = nullptr;

static std::string jstringToString(JNIEnv* env, jstring value) {
    if (!value) return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string result = chars ? chars : "";
    if (chars) env->ReleaseStringUTFChars(value, chars);
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_com_marv_engine_MarvActivity_nativeOnMarvCommand(
    JNIEnv* env, jclass, jstring id, jstring type, jstring payload) {
    AppState* state = gAppState;
    if (!state) return;
    AppState::RemoteCommand command{
        jstringToString(env, id), jstringToString(env, type), jstringToString(env, payload)
    };
    if (command.id.empty() || command.type.empty()) return;
    std::lock_guard<std::mutex> lock(state->remoteMutex);
    state->remoteCommands.push_back(std::move(command));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_marv_engine_MarvActivity_nativeTakeMarvResult(JNIEnv* env, jclass) {
    AppState* state = gAppState;
    if (!state) return nullptr;
    std::string result;
    {
        std::lock_guard<std::mutex> lock(state->remoteMutex);
        if (state->remoteResults.empty()) return nullptr;
        result = std::move(state->remoteResults.front().json);
        state->remoteResults.erase(state->remoteResults.begin());
    }
    return env->NewStringUTF(result.c_str());
}

static std::string jsonString(const std::string& json, const char* key, const std::string& fallback = {}) {
    const std::regex pattern(std::string("\"") + key + "\"\\s*:\\s*\"((?:\\\\.|[^\"])*)\"");
    std::smatch match;
    return std::regex_search(json, match, pattern) ? match[1].str() : fallback;
}

static std::array<float, 3> jsonVector(const std::string& json, const char* key,
                                       const std::array<float, 3>& fallback) {
    const std::regex pattern(std::string("\"") + key + "\"\\s*:\\s*\\[\\s*([-+0-9.eE]+)\\s*,\\s*([-+0-9.eE]+)\\s*,\\s*([-+0-9.eE]+)\\s*\\]");
    std::smatch match;
    if (!std::regex_search(json, match, pattern)) return fallback;
    try {
        return {std::stof(match[1].str()), std::stof(match[2].str()), std::stof(match[3].str())};
    } catch (...) { return fallback; }
}

static std::string jsonEscape(const std::string& value) {
    std::string out;
    for (char c : value) {
        if (c == '\\' || c == '"') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out;
}

static std::string editorStateJson(const marv::editor::EditorScene& scene) {
    std::string nodes = "[";
    bool first = true;
    auto appendNode = [&](auto&& self, marv::editor::NodeId id) -> void {
        const auto* node = scene.find(id);
        if (!node) return;
        if (!first) nodes += ",";
        first = false;
        const auto& t = node->transform;
        nodes += "{\"id\":\"" + std::to_string(node->id) +
            "\",\"name\":\"" + jsonEscape(node->name) +
            "\",\"parent_id\":\"" + std::to_string(node->parent) +
            "\",\"position\":[" + std::to_string(t.position[0]) + "," + std::to_string(t.position[1]) + "," + std::to_string(t.position[2]) +
            "],\"rotation\":[" + std::to_string(t.rotation[0]) + "," + std::to_string(t.rotation[1]) + "," + std::to_string(t.rotation[2]) +
            "],\"scale\":[" + std::to_string(t.scale[0]) + "," + std::to_string(t.scale[1]) + "," + std::to_string(t.scale[2]) +
            "],\"asset\":\"" + jsonEscape(node->modelAsset) +
            "\",\"visible\":" + (node->visible ? "true" : "false") +
            ",\"locked\":" + (node->locked ? "true" : "false") + "}";
        for (const auto child : scene.childrenOf(id)) self(self, child);
    };
    for (const auto root : scene.roots()) appendNode(appendNode, root);
    nodes += "]";
    return "{\"document\":{\"node_count\":" + std::to_string(scene.size()) +
        ",\"nodes\":" + nodes + "},\"runtime\":{\"renderer\":\"vulkan\",\"viewport_capture\":\"not_implemented\",\"play_mode\":\"not_implemented\"}}";
}

static void processRemoteCommands(AppState& state) {
    std::vector<AppState::RemoteCommand> commands;
    {
        std::lock_guard<std::mutex> lock(state.remoteMutex);
        commands.swap(state.remoteCommands);
    }
    for (const auto& command : commands) {
        bool success = false;
        std::string message;
        std::string detail = "{}";
        const std::string& p = command.payload;
        if (command.type == "get_editor_state") {\n            success = true;\n            message = "Live CPU-side editor document snapshot.";\n            detail = editorStateJson(state.editorScene);\n        } else if (command.type == "create_scene") {
            const std::string name = jsonString(p, "name", "Scene");
            state.editorScene.clear();
            const auto id = state.editorScene.createNode(name);
            success = id != 0;
            message = success ? "Scene document created; renderer integration is pending." : "Could not create scene document.";
            if (success) detail = "{\"scene_id\":\"" + std::to_string(id) + "\"}";
        } else if (command.type == "add_object") {
            const std::string name = jsonString(p, "name", "Entity");
            const auto id = state.editorScene.createNode(name);
            if (id != 0) {
                marv::editor::Transform t;
                t.position = jsonVector(p, "position", t.position);
                t.rotation = jsonVector(p, "rotation", t.rotation);
                t.scale = jsonVector(p, "scale", t.scale);
                state.editorScene.setTransform(id, t);
                const std::string asset = jsonString(p, "asset");
                if (!asset.empty()) state.editorScene.setModelAsset(id, asset);
                success = true;
                message = "Object added to the editor scene document; viewport rendering is not wired yet.";
                detail = "{\"object_id\":\"" + std::to_string(id) + "\"}";
            } else message = "Could not add object.";
        } else if (command.type == "set_transform") {
            const std::string rawId = jsonString(p, "object_id");
            try {
                const auto id = static_cast<marv::editor::NodeId>(std::stoull(rawId));
                const auto* current = state.editorScene.find(id);
                if (current) {
                    auto t = current->transform;
                    t.position = jsonVector(p, "position", t.position);
                    t.rotation = jsonVector(p, "rotation", t.rotation);
                    t.scale = jsonVector(p, "scale", t.scale);
                    success = state.editorScene.setTransform(id, t);
                }
            } catch (...) { success = false; }
            message = success ? "Transform updated in editor scene document." : "Object ID not found or invalid.";
        } else if (command.type == "run_scene") {
            message = "Run command received, but editor play-mode integration is not implemented.";
        } else if (command.type == "capture_viewport") {
            message = "Capture command received, but editor viewport capture/upload is not implemented.";
        } else if (command.type == "create_project") {
            message = "Project filesystem creation is not implemented in this bridge version.";
        } else {
            message = "Unsupported Marv command type.";
        }
        const std::string result = "{\"id\":\"" + jsonEscape(command.id) +
            "\",\"state\":\"" + (success ? "succeeded" : "failed") +
            "\",\"result\":{\"message\":\"" + jsonEscape(message) + "\"," +
            "\"details\":" + detail + "}}";
        std::lock_guard<std::mutex> lock(state.remoteMutex);
        state.remoteResults.push_back({result});
    }
}

static void onAppCmd(android_app* app, int32_t cmd) {
    auto* st = static_cast<AppState*>(app->userData);
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window && !st->game.ready()) {
                st->hasWindow = st->game.init(app->window, ANativeWindow_getWidth(app->window), ANativeWindow_getHeight(app->window));
            }
            break;
        case APP_CMD_TERM_WINDOW:
            st->game.shutdown();
            st->hasWindow = false;
            break;
        case APP_CMD_GAINED_FOCUS: st->focused = true; break;
        case APP_CMD_LOST_FOCUS: st->focused = false; break;
        default: break;
    }
}

static int32_t onInput(android_app* app, AInputEvent* event) {
    auto* st = static_cast<AppState*>(app->userData);
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return 0;
    int32_t action = AMotionEvent_getAction(event);
    int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
    size_t idx = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    switch (masked) {
        case AMOTION_EVENT_ACTION_DOWN:
        case AMOTION_EVENT_ACTION_POINTER_DOWN:
            st->game.onTouchDown(AMotionEvent_getPointerId(event, idx), AMotionEvent_getX(event, idx), AMotionEvent_getY(event, idx));
            break;
        case AMOTION_EVENT_ACTION_MOVE:
            for (size_t i = 0; i < AMotionEvent_getPointerCount(event); ++i)
                st->game.onTouchMove(AMotionEvent_getPointerId(event, i), AMotionEvent_getX(event, i), AMotionEvent_getY(event, i));
            break;
        case AMOTION_EVENT_ACTION_UP:
        case AMOTION_EVENT_ACTION_POINTER_UP:
        case AMOTION_EVENT_ACTION_CANCEL:
            st->game.onTouchUp(AMotionEvent_getPointerId(event, idx), AMotionEvent_getX(event, idx), AMotionEvent_getY(event, idx));
            break;
        default: break;
    }
    return 1;
}

void android_main(android_app* app) {
    AppState state;
    app->userData = &state;
    gAppState = &state;
    app->onAppCmd = onAppCmd;
    app->onInputEvent = onInput;
    fs::setAssetManager(app->activity->assetManager);

    auto last = std::chrono::steady_clock::now();
    while (true) {
        int events = 0;
        android_poll_source* source = nullptr;
        int timeout = (state.hasWindow && state.focused) ? 0 : -1;
        while (ALooper_pollOnce(timeout, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested) {
                state.game.shutdown();
                gAppState = nullptr;
                return;
            }
            timeout = (state.hasWindow && state.focused) ? 0 : -1;
        }
        auto now = std::chrono::steady_clock::now();
        float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.05f);
        last = now;
        processRemoteCommands(state);
        if (state.hasWindow && state.game.ready()) {
            state.game.update(dt);
            state.game.render(dt, &state.editorScene);
        }
    }
}
