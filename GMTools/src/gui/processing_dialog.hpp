#pragma once

#include "gmtools/gmtools.hpp"
#include "gmtools/processing.hpp"

#include <QDialog>

#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;

namespace gmtools::gui {

class AnalysisPlot;

// Independent signal-processing window. It works on an immutable snapshot of
// the imported record so later edits in the main window cannot change the data
// behind a running calculation or an export.
class ProcessingDialog final : public QDialog {
    Q_OBJECT
public:
    ProcessingDialog(FileData data, std::filesystem::path source, std::size_t channel, QWidget* parent = nullptr);

    // Replaces the ordered step list; the caller decides when to run it. Used by
    // automation and by the "load recipe" path so both share one entry point.
    void set_operations(std::vector<ProcessingOperation> operations);

protected:
    void closeEvent(QCloseEvent* event) override;
    void reject() override;

private:
    void build_layout();
    void reload_channels();
    void refresh_time_plot();
    void refresh_spectrum();
    void refresh_summary();
    void invalidate_result();
    void add_operation();
    void edit_selected();
    void remove_selected();
    void move_selected(int delta);
    void load_recipe();
    void save_recipe();
    void start_processing();
    void cancel_processing();
    void export_processed();
    void analyze_processed();
    void save_image();
    void set_busy(bool busy);
    void update_actions();
    std::optional<std::size_t> selected_step() const;
    void refresh_step_list();
    QString describe_operation(const ProcessingOperation& operation) const;
    const Trace* current_trace() const;

    std::shared_ptr<const FileData> data_;
    std::filesystem::path source_;
    std::size_t channel_{1};
    std::vector<ProcessingOperation> operations_;
    std::optional<ProcessingResult> result_;
    std::shared_ptr<std::atomic<bool>> stop_;
    bool busy_{};
    bool closing_{};
    unsigned generation_{};

    QComboBox* channel_box_{};
    QListWidget* steps_{};
    QPushButton* edit_button_{};
    QPushButton* remove_button_{};
    QPushButton* up_button_{};
    QPushButton* down_button_{};
    QTabWidget* tabs_{};
    AnalysisPlot* time_plot_{};
    AnalysisPlot* spectrum_plot_{};
    QComboBox* spectrum_kind_{};
    QLabel* summary_label_{};
    QPlainTextEdit* diagnostics_{};
    QLabel* status_{};
    QPushButton* process_button_{};
    QPushButton* cancel_button_{};
    QPushButton* export_button_{};
    QPushButton* analyze_button_{};
    QPushButton* image_button_{};
};

}  // namespace gmtools::gui
