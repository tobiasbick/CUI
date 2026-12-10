/* On Win32 and X11: cui_app_wake from a worker thread ends an idle frame's wait, and a
 * window close request ends the loop or, intercepted, waits for the app. */
#define _POSIX_C_SOURCE 200809L
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <X11/Xlib.h>
#include <pthread.h>
#include <stdint.h>
#include <time.h>
#endif
#include <cui/cui_app.h>
#include <stdio.h>
#include <stdlib.h>

static int failures;

static void expect(bool ok, const char *what) {
    printf("%s: %s\n", ok ? "ok" : "fail", what);
    if (!ok) failures++;
}

#ifdef _WIN32
static DWORD WINAPI wake_worker(void *arg) {
    Sleep(150);
    cui_app_wake(arg);
    return 0;
}

/* What the system's close button sends. */
static bool post_close(cui_app *app) {
    return PostMessageW(cui_app_native_window(app), WM_CLOSE, 0, 0) != 0;
}
#else
static void *wake_worker(void *arg) {
    nanosleep(&(struct timespec){ .tv_nsec = 150000000 }, NULL);
    cui_app_wake(arg);
    return NULL;
}

/* What a window manager sends for the close button, from a connection of its own. */
static bool post_close(cui_app *app) {
    Display *display = XOpenDisplay(NULL);
    if (!display) return false;
    XEvent event = { 0 };
    event.xclient.type = ClientMessage;
    event.xclient.window = (Window)(uintptr_t)cui_app_native_window(app);
    event.xclient.message_type = XInternAtom(display, "WM_PROTOCOLS", False);
    event.xclient.format = 32;
    event.xclient.data.l[0] = (long)XInternAtom(display, "WM_DELETE_WINDOW", False);
    bool posted = XSendEvent(display, event.xclient.window, False, NoEventMask, &event) != 0;
    XSync(display, False);
    XCloseDisplay(display);
    return posted;
}
#endif

/* Draws frames until the app has nothing left to animate, so the next frame sleeps. */
static bool settle(cui_app *app) {
    cui_ctx *ui = cui_app_ui(app);
    for (int i = 0; i < 5; i++) {
        cui_request_redraw(ui);
        if (!cui_app_frame(app)) return false;
    }
    return !cui_needs_redraw(ui) && cui_next_wakeup(ui) < 0;
}

static void test_worker_wakes_idle_frame(cui_app *app) {
    cui_ctx *ui = cui_app_ui(app);
    expect(settle(app), "the next frame has no redraw or timer");
    double start = cui_time(ui);
#ifdef _WIN32
    HANDLE worker = CreateThread(NULL, 0, wake_worker, app, 0, NULL);
    bool started = worker != NULL;
#else
    pthread_t worker;
    bool started = pthread_create(&worker, NULL, wake_worker, app) == 0;
#endif
    expect(started, "start the wake worker");
    if (!started) return;
    bool running = cui_app_frame(app);
    double elapsed = cui_time(ui) - start;
#ifdef _WIN32
    WaitForSingleObject(worker, INFINITE);
    CloseHandle(worker);
#else
    pthread_join(worker, NULL);
#endif
    printf("idle frame waited %.0f ms\n", elapsed * 1000);
    expect(running && elapsed >= 0.075 && elapsed < 2, "the worker's wake ends the idle frame's wait");
}

static void test_wakes_share_one_frame(cui_app *app) {
    cui_ctx *ui = cui_app_ui(app);
    expect(settle(app), "settle before the wakes");
    for (int i = 0; i < 20000; i++) cui_app_wake(app);   /* more than a Windows message queue holds */
    double start = cui_time(ui);
    expect(cui_app_frame(app) && cui_time(ui) - start < 1, "a wake before the wait ends it at once");
    cui_request_wakeup(ui, 0.2f);
    start = cui_time(ui);
    bool running = cui_app_frame(app);
    double elapsed = cui_time(ui) - start;
    printf("frame after the wakes waited %.0f ms\n", elapsed * 1000);
    expect(running && elapsed >= 0.15, "the wakes before that frame left none for the next");
}

static void test_intercepted_close(cui_app *app) {
    cui_app_set_intercept_close(app, true);
    expect(!cui_app_close_requested(app), "no close request at first");
    expect(post_close(app) && cui_app_frame(app), "an intercepted close keeps the loop running");
    expect(cui_app_close_requested(app) && !cui_app_close_requested(app), "the request reads true once");
    expect(post_close(app) && post_close(app) && cui_app_frame(app) && cui_app_close_requested(app)
           && !cui_app_close_requested(app), "two requests before the read count as one");
    expect(post_close(app) && cui_app_frame(app), "a third request is kept");
    cui_app_set_intercept_close(app, false);
    expect(!cui_app_close_requested(app), "turning interception off drops the pending request");
    cui_app_set_intercept_close(app, true);
    cui_app_quit(app);
    expect(!cui_app_frame(app), "cui_app_quit ends an intercepting loop");
}

int main(void) {
#ifndef _WIN32
    if (!getenv("DISPLAY")) return 77;
#endif
    cui_app_desc desc = { .title = "App events", .hidden = true, .renderer = CUI_RENDERER_SOFTWARE };
    cui_app *app = cui_app_create(&desc);
    expect(app != NULL, "create the loop-form app");
    if (!app) return 1;
    cui_app_wake(NULL);
    test_worker_wakes_idle_frame(app);
    test_wakes_share_one_frame(app);
    test_intercepted_close(app);
    cui_app_destroy(app);

    app = cui_app_create(&desc);
    expect(app != NULL, "create an app that does not intercept");
    if (!app) return 1;
    expect(post_close(app) && !cui_app_frame(app), "a close request ends the loop by default");
    cui_app_destroy(app);
    return failures != 0;
}
