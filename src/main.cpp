#include "app/app.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

static void usage() {
    printf("universe [--seed S] [--size WxH] [--fullscreen] [--script FILE]\n");
}

int main(int argc, char** argv) {
    AppOptions o;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--seed") && i + 1 < argc) o.seed = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%dx%d", &o.width, &o.height);
        else if (!strcmp(argv[i], "--fullscreen")) o.fullscreen = true;
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) o.script = argv[++i];
        else { usage(); return 1; }
    }
    // The App is intentionally leaked: GPU objects need a live context to be
    // freed and background generation jobs may still be running, so the process
    // exits without running destructors.
    App* app = new App(o);
    int rc = app->run();
    fflush(stdout);
    fflush(stderr);
    _exit(rc);
}
