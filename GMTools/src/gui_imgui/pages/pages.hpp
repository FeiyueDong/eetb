#pragma once

namespace gmtools::imgui {

class App;

void draw_pages(App& app);
void draw_time_history_page(App& app);
void draw_processing_panel(App& app);
void draw_spectrum_page(App& app);
void draw_response_spectrum_page(App& app);
void draw_ground_motion_page(App& app);

} // namespace gmtools::imgui
