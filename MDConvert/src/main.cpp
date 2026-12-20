#include "app.hpp"

int main() {
    mdc::App app;
    if (!app.init()) return 1;
    return app.run();
}
