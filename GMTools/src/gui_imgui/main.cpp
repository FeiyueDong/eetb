#include "app.hpp"

int main() {
    gmtools::imgui::App app;
    if (!app.init())
        return 1;
    return app.run();
}
