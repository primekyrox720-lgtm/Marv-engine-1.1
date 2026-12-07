// Point d'entree Android (NativeActivity + android_native_app_glue)
#include "../engine/FileSystem.h"
#include "Game.h"
#include <android/log.h>
#include <android_native_app_glue.h>
#include <chrono>

struct AppState {
    Game game;
    bool hasWindow = false;
    bool focused = false;
};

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
                return;
            }
            timeout = (state.hasWindow && state.focused) ? 0 : -1;
        }
        auto now = std::chrono::steady_clock::now();
        float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.05f);
        last = now;
        if (state.hasWindow && state.game.ready()) {
            state.game.update(dt);
            state.game.render(dt);
        }
    }
}
