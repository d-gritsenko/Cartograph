#include "ui/app.h"

int main(int argc, char **argv) {
    const char *db_path = (argc > 1 && argv[1][0] != '\0') ? argv[1] : "build/world.db";
    return app_run(db_path);
}
