#include "processing_dialog.hpp"

#include "analysis_dialog.hpp"
#include "analysis_plot.hpp"

#include "gmtools/analysis.hpp"
#include "background_task.hpp"
#include "core/detail.hpp"
#include "export_options.hpp"

#include <QBuffer>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <span>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gmtools::gui {
namespace {

const Trace* trace_at(const FileData& data, std::size_t channel) {
    if (channel < 1 || channel > data.traces.size())
        return nullptr;
    return &data.traces[channel - 1];
}

QString channel_text(const FileData& data, std::size_t channel) {
    const Trace* trace = trace_at(data, channel);
    if (trace == nullptr)
        return QStringLiteral("CH%1").arg(channel, 2, 10, QLatin1Char('0'));
    QString label = QString::fromStdString(trace->name);
    if (label.isEmpty())
        label = QStringLiteral("CH%1").arg(channel, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1 · %2 · %3")
        .arg(label, QString::fromUtf8(name(trace->quantity).data()), QString::fromUtf8(name(trace->unit).data()));
}

QString number(double value, int decimals = 6) {
    if (!std::isfinite(value))
        return QStringLiteral("—");
    const double magnitude = std::abs(value);
    if ((magnitude != 0.0 && magnitude < 1e-3) || magnitude >= 1e5)
        return QString::number(value, 'e', std::max(decimals - 2, 3));
    return QString::number(value, 'g', decimals);
}

std::optional<double> parse_pair_number(const QString& text, bool& by_time) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return std::nullopt;
    bool ok = false;
    const double value = trimmed.toDouble(&ok);
    if (!ok)
        return std::nullopt;
    by_time = trimmed.contains(QLatin1Char('.')) || trimmed.contains(QLatin1Char('e')) || trimmed.contains(QLatin1Char('E'));
    return value;
}

// The crop dialog exposes an explicit mode: a time range in seconds or a
// 1-based inclusive sample range. The mode is never guessed from the text.
bool edit_crop(QWidget* parent, CropOptions& options, bool allow_empty) {
    QDialog dialog(parent);
    dialog.setWindowTitle(ProcessingDialog::tr("Crop time history"));
    auto* layout = new QFormLayout(&dialog);
    auto* mode = new QComboBox(&dialog);
    mode->addItem(ProcessingDialog::tr("By time (seconds)"), 0);
    mode->addItem(ProcessingDialog::tr("By sample index (1-based)"), 1);
    auto* first = new QLineEdit(&dialog);
    auto* last = new QLineEdit(&dialog);
    auto* first_label = new QLabel(ProcessingDialog::tr("Start"), &dialog);
    auto* last_label = new QLabel(ProcessingDialog::tr("End"), &dialog);
    const bool time_mode = options.start_seconds.has_value();
    mode->setCurrentIndex(time_mode ? 0 : 1);
    if (time_mode) {
        first->setText(QString::number(*options.start_seconds, 'g', 12));
        last->setText(QString::number(*options.end_seconds, 'g', 12));
    } else {
        if (options.first_sample)
            first->setText(QString::number(*options.first_sample));
        if (options.last_sample)
            last->setText(QString::number(*options.last_sample));
    }
    layout->addRow(ProcessingDialog::tr("Mode"), mode);
    layout->addRow(first_label, first);
    layout->addRow(last_label, last);
    auto* hint = new QLabel(ProcessingDialog::tr("Both ends are inclusive. A time range starts at the first sample "
                                                 "and uses the channel sampling interval."),
                            &dialog);
    hint->setWordWrap(true);
    layout->addRow(hint);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto update_labels = [mode, first, last, first_label, last_label](int index) {
        first_label->setText(index == 0 ? ProcessingDialog::tr("Start (s)") : ProcessingDialog::tr("First sample"));
        last_label->setText(index == 0 ? ProcessingDialog::tr("End (s)") : ProcessingDialog::tr("Last sample"));
        first->setPlaceholderText(index == 0 ? QStringLiteral("0") : QStringLiteral("1"));
        last->setPlaceholderText(index == 0 ? QStringLiteral("20") : QStringLiteral("2000"));
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, update_labels);
    update_labels(mode->currentIndex());
    if (dialog.exec() != QDialog::Accepted)
        return false;
    if (allow_empty)
        return true;
    bool ok_first = false;
    bool ok_last = false;
    const double first_value = first->text().toDouble(&ok_first);
    const double last_value = last->text().toDouble(&ok_last);
    if (!ok_first || !ok_last || first->text().trimmed().isEmpty() || last->text().trimmed().isEmpty()) {
        QMessageBox::warning(&dialog, ProcessingDialog::tr("Crop"), ProcessingDialog::tr("Enter two numeric values."));
        return false;
    }
    if (last_value < first_value) {
        QMessageBox::warning(&dialog, ProcessingDialog::tr("Crop"),
                             ProcessingDialog::tr("The end must not precede the start."));
        return false;
    }
    if (mode->currentData().toInt() == 0) {
        if (first_value < 0.0) {
            QMessageBox::warning(&dialog, ProcessingDialog::tr("Crop"),
                                 ProcessingDialog::tr("A start time cannot be negative."));
            return false;
        }
        options = CropOptions{};
        options.start_seconds = first_value;
        options.end_seconds = last_value;
    } else {
        if (first_value < 1.0 || last_value < 1.0) {
            QMessageBox::warning(&dialog, ProcessingDialog::tr("Crop"),
                                 ProcessingDialog::tr("Sample indices start at 1."));
            return false;
        }
        options = CropOptions{};
        options.first_sample = static_cast<std::size_t>(std::llround(first_value));
        options.last_sample = static_cast<std::size_t>(std::llround(last_value));
    }
    return true;
}

bool edit_filter(QWidget* parent, ButterworthOptions& options) {
    QDialog dialog(parent);
    dialog.setWindowTitle(ProcessingDialog::tr("Butterworth filter"));
    auto* layout = new QFormLayout(&dialog);
    auto* mode = new QComboBox(&dialog);
    for (const FilterMode value : {FilterMode::LowPass, FilterMode::HighPass, FilterMode::BandPass, FilterMode::BandStop}) {
        mode->addItem(QString::fromUtf8(name(value).data()), static_cast<int>(value));
        mode->setItemData(mode->count() - 1,
                          ProcessingDialog::tr("low-pass: keeps frequencies below the cutoff\n"
                                               "high-pass: keeps frequencies above the cutoff\n"
                                               "band-pass: keeps frequencies between the limits\n"
                                               "band-stop: removes frequencies between the limits"),
                          Qt::ToolTipRole);
    }
    mode->setCurrentIndex(std::max(0, mode->findData(static_cast<int>(options.mode))));
    auto* order = new QSpinBox(&dialog);
    order->setRange(1, 4);
    order->setValue(options.order);
    auto* cutoff = new QDoubleSpinBox(&dialog);
    cutoff->setRange(0.0, 1e9);
    cutoff->setDecimals(4);
    cutoff->setValue(options.cutoff_hz);
    cutoff->setSuffix(QStringLiteral(" Hz"));
    auto* low = new QDoubleSpinBox(&dialog);
    low->setRange(0.0, 1e9);
    low->setDecimals(4);
    low->setValue(options.low_hz);
    low->setSuffix(QStringLiteral(" Hz"));
    auto* high = new QDoubleSpinBox(&dialog);
    high->setRange(0.0, 1e9);
    high->setDecimals(4);
    high->setValue(options.high_hz);
    high->setSuffix(QStringLiteral(" Hz"));
    auto* zero_phase = new QCheckBox(ProcessingDialog::tr("Zero phase (forward and backward pass)"), &dialog);
    zero_phase->setChecked(options.zero_phase);
    auto* cutoff_row = new QWidget(&dialog);
    auto* cutoff_layout = new QHBoxLayout(cutoff_row);
    cutoff_layout->setContentsMargins(0, 0, 0, 0);
    cutoff_layout->addWidget(new QLabel(ProcessingDialog::tr("Cutoff"), cutoff_row));
    cutoff_layout->addWidget(cutoff);
    auto* band_row = new QWidget(&dialog);
    auto* band_layout = new QHBoxLayout(band_row);
    band_layout->setContentsMargins(0, 0, 0, 0);
    band_layout->addWidget(new QLabel(ProcessingDialog::tr("Low"), band_row));
    band_layout->addWidget(low);
    band_layout->addWidget(new QLabel(ProcessingDialog::tr("High"), band_row));
    band_layout->addWidget(high);
    layout->addRow(ProcessingDialog::tr("Mode"), mode);
    layout->addRow(ProcessingDialog::tr("Order"), order);
    layout->addRow(cutoff_row);
    layout->addRow(band_row);
    layout->addRow(zero_phase);
    auto* note = new QLabel(ProcessingDialog::tr("Cutoffs must stay below the Nyquist frequency. Order 2 is the "
                                                 "usual engineering default."),
                            &dialog);
    note->setWordWrap(true);
    layout->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto update_rows = [mode, cutoff_row, band_row](int index) {
        const FilterMode kind = static_cast<FilterMode>(mode->itemData(index).toInt());
        const bool band = kind == FilterMode::BandPass || kind == FilterMode::BandStop;
        cutoff_row->setVisible(!band);
        band_row->setVisible(band);
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, update_rows);
    update_rows(mode->currentIndex());
    if (dialog.exec() != QDialog::Accepted)
        return false;
    options.mode = static_cast<FilterMode>(mode->currentData().toInt());
    options.order = order->value();
    options.zero_phase = zero_phase->isChecked();
    if (options.mode == FilterMode::BandPass || options.mode == FilterMode::BandStop) {
        options.low_hz = low->value();
        options.high_hz = high->value();
        if (!(options.low_hz > 0.0) || !(options.high_hz > options.low_hz)) {
            QMessageBox::warning(&dialog, ProcessingDialog::tr("Butterworth filter"),
                                 ProcessingDialog::tr("The band limits must be positive and the upper limit must be "
                                                      "above the lower limit."));
            return false;
        }
    } else {
        options.cutoff_hz = cutoff->value();
        if (!(options.cutoff_hz > 0.0)) {
            QMessageBox::warning(&dialog, ProcessingDialog::tr("Butterworth filter"),
                                 ProcessingDialog::tr("The cutoff frequency must be positive."));
            return false;
        }
    }
    return true;
}

bool edit_resample(QWidget* parent, ResampleOptions& options) {
    QDialog dialog(parent);
    dialog.setWindowTitle(ProcessingDialog::tr("Resample"));
    auto* layout = new QFormLayout(&dialog);
    auto* rate = new QDoubleSpinBox(&dialog);
    rate->setRange(0.001, 1e6);
    rate->setDecimals(6);
    rate->setValue(options.target_sampling_rate_hz > 0.0 ? options.target_sampling_rate_hz : 100.0);
    rate->setSuffix(QStringLiteral(" Hz"));
    layout->addRow(ProcessingDialog::tr("Target rate"), rate);
    auto* note = new QLabel(ProcessingDialog::tr("Basic linear interpolation on the new grid. Downsampling first "
                                                 "applies a 4th-order zero-phase low-pass at 80% of the new Nyquist "
                                                 "frequency."),
                            &dialog);
    note->setWordWrap(true);
    layout->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    options = ResampleOptions{rate->value(), ResampleMethod::LinearV1};
    return true;
}

bool edit_integration(QWidget* parent, IntegrationOptions& options, QString output_unit) {
    QDialog dialog(parent);
    dialog.setWindowTitle(ProcessingDialog::tr("Integrate"));
    auto* layout = new QFormLayout(&dialog);
    auto* initial = new QDoubleSpinBox(&dialog);
    initial->setRange(-1e12, 1e12);
    initial->setDecimals(9);
    initial->setValue(options.initial_value);
    initial->setSuffix(QStringLiteral(" ") + output_unit);
    layout->addRow(ProcessingDialog::tr("Initial value"), initial);
    auto* note = new QLabel(ProcessingDialog::tr("Cumulative trapezoidal integration in SI units. A non-zero "
                                                 "initial value is only unambiguous when every selected channel "
                                                 "has the same input quantity."),
                            &dialog);
    note->setWordWrap(true);
    layout->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    options.initial_value = initial->value();
    return true;
}

bool edit_detrend(QWidget* parent, DetrendOptions& options) {
    QDialog dialog(parent);
    dialog.setWindowTitle(ProcessingDialog::tr("Detrend"));
    auto* layout = new QFormLayout(&dialog);
    auto* order = new QComboBox(&dialog);
    order->addItem(ProcessingDialog::tr("Constant (remove mean)"), 0);
    order->addItem(ProcessingDialog::tr("Linear"), 1);
    order->setCurrentIndex(options.order == 0 ? 0 : 1);
    layout->addRow(ProcessingDialog::tr("Model"), order);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    options.order = order->currentData().toInt();
    return true;
}

}  // namespace

ProcessingDialog::ProcessingDialog(FileData data, std::filesystem::path source, std::size_t channel, QWidget* parent)
    : QDialog(parent), data_(std::make_shared<FileData>(std::move(data))), source_(std::move(source)),
      channel_(channel < 1 || channel > data_->traces.size() ? 1 : channel) {
    setWindowTitle(tr("Signal processing · %1").arg(QString::fromStdString(path_to_utf8(source_.filename()))));
    resize(1180, 800);
    build_layout();
    reload_channels();
    refresh_time_plot();
    refresh_summary();
    update_actions();
}

const Trace* ProcessingDialog::current_trace() const { return trace_at(*data_, channel_); }

void ProcessingDialog::set_operations(std::vector<ProcessingOperation> operations) {
    operations_ = std::move(operations);
    refresh_step_list();
    invalidate_result();
}

void ProcessingDialog::build_layout() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(10);

    auto* header = new QHBoxLayout();
    auto* heading = new QLabel(tr("Signal processing"), this);
    QFont heading_font = heading->font();
    heading_font.setPointSizeF(heading_font.pointSizeF() + 3.0);
    heading_font.setBold(true);
    heading->setFont(heading_font);
    header->addWidget(heading);
    header->addStretch(1);
    header->addWidget(new QLabel(tr("Channel"), this));
    channel_box_ = new QComboBox(this);
    channel_box_->setMinimumWidth(280);
    header->addWidget(channel_box_);
    root->addLayout(header);

    auto* selection_row = new QHBoxLayout();
    selection_row->addWidget(new QLabel(tr("Channels to process"), this));
    selection_ = new QListWidget(this);
    selection_->setSelectionMode(QAbstractItemView::NoSelection);
    selection_->setMaximumHeight(104);
    selection_row->addWidget(selection_, 1);
    auto* selection_buttons = new QVBoxLayout();
    auto* all_channels = new QPushButton(tr("All"), this);
    auto* no_channels = new QPushButton(tr("None"), this);
    selection_buttons->addWidget(all_channels);
    selection_buttons->addWidget(no_channels);
    selection_buttons->addStretch(1);
    selection_row->addLayout(selection_buttons);
    root->addLayout(selection_row);

    auto* file_line = new QLabel(tr("Source file: %1").arg(QString::fromStdString(path_to_utf8(source_))), this);
    file_line->setTextInteractionFlags(Qt::TextSelectableByMouse);
    file_line->setToolTip(tr("The processing window works on a snapshot; the file on disk is never modified."));
    root->addWidget(file_line);

    auto* body = new QHBoxLayout();
    body->setSpacing(12);
    root->addLayout(body, 1);

    auto* left = new QVBoxLayout();
    left->setSpacing(6);
    left->addWidget(new QLabel(tr("Steps"), this));
    steps_ = new QListWidget(this);
    steps_->setMinimumWidth(300);
    steps_->setSelectionMode(QAbstractItemView::SingleSelection);
    left->addWidget(steps_, 1);

    auto* step_buttons = new QHBoxLayout();
    auto* add = new QToolButton(this);
    add->setText(tr("Add step"));
    add->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(add);
    const auto add_action = [&](const QString& text, auto&& handler) {
        QAction* action = menu->addAction(text);
        connect(action, &QAction::triggered, this, handler);
    };
    add_action(tr("Crop…"), [this] {
        CropOptions options;
        if (!edit_crop(this, options, false))
            return;
        operations_.push_back(options);
        refresh_step_list();
        invalidate_result();
    });
    add_action(tr("Remove mean"), [this] {
        // Mean removal is the zero-order detrend; there is no separate step.
        operations_.push_back(DetrendOptions{0});
        refresh_step_list();
        invalidate_result();
    });
    add_action(tr("Detrend…"), [this] {
        DetrendOptions options;
        if (!edit_detrend(this, options))
            return;
        operations_.push_back(options);
        refresh_step_list();
        invalidate_result();
    });
    add_action(tr("Butterworth filter…"), [this] {
        ButterworthOptions options;
        if (!edit_filter(this, options))
            return;
        operations_.push_back(options);
        refresh_step_list();
        invalidate_result();
    });
    add_action(tr("Integrate"), [this] {
        IntegrationOptions options;
        const Trace* trace = current_trace();
        if (trace == nullptr)
            return;
        const bool velocity = trace->quantity == Quantity::Acceleration;
        if (!edit_integration(this, options, velocity ? QStringLiteral("m/s") : QStringLiteral("m")))
            return;
        operations_.push_back(options);
        refresh_step_list();
        invalidate_result();
    });
    add_action(tr("Differentiate"), [this] {
        const Trace* trace = current_trace();
        if (trace == nullptr)
            return;
        const QString text = trace->quantity == Quantity::Velocity
                                 ? tr("The velocity channel becomes an acceleration channel. Differentiation amplifies "
                                      "high-frequency noise; add a low-pass filter before this step if needed.")
                                 : tr("The displacement channel becomes a velocity channel. Differentiation amplifies "
                                      "high-frequency noise; add a low-pass filter before this step if needed.");
        if (QMessageBox::question(this, tr("Differentiate"), text) != QMessageBox::Yes)
            return;
        operations_.push_back(DifferentiationOptions{});
        refresh_step_list();
        invalidate_result();
    });
    add_action(tr("Resample…"), [this] {
        ResampleOptions options;
        if (!edit_resample(this, options))
            return;
        operations_.push_back(options);
        refresh_step_list();
        invalidate_result();
    });
    add->setMenu(menu);
    step_buttons->addWidget(add);
    edit_button_ = new QPushButton(tr("Edit…"), this);
    remove_button_ = new QPushButton(tr("Remove"), this);
    up_button_ = new QPushButton(tr("Up"), this);
    down_button_ = new QPushButton(tr("Down"), this);
    step_buttons->addWidget(edit_button_);
    step_buttons->addWidget(remove_button_);
    step_buttons->addWidget(up_button_);
    step_buttons->addWidget(down_button_);
    step_buttons->addStretch(1);
    left->addLayout(step_buttons);

    auto* recipe_row = new QHBoxLayout();
    auto* load = new QPushButton(tr("Load recipe…"), this);
    auto* save = new QPushButton(tr("Save recipe…"), this);
    recipe_row->addWidget(load);
    recipe_row->addWidget(save);
    recipe_row->addStretch(1);
    left->addLayout(recipe_row);
    body->addLayout(left);

    auto* right = new QVBoxLayout();
    tabs_ = new QTabWidget(this);
    auto* comparison_page = new QWidget(tabs_);
    auto* comparison_layout = new QVBoxLayout(comparison_page);
    comparison_layout->setContentsMargins(0, 0, 0, 0);
    time_plot_ = new AnalysisPlot(comparison_page);
    time_plot_->set_empty_text(tr("Run the processing to compare the original and processed waveform."));
    time_plot_second_ = new AnalysisPlot(comparison_page);
    time_plot_second_->set_empty_text(tr("The processed waveform is shown here when it uses another quantity."));
    time_plot_second_->hide();
    comparison_layout->addWidget(time_plot_, 1);
    comparison_layout->addWidget(time_plot_second_, 1);
    tabs_->addTab(comparison_page, tr("Comparison"));

    spectrum_page_ = new QWidget(tabs_);
    QWidget* spectrum_page = spectrum_page_;
    auto* spectrum_layout = new QVBoxLayout(spectrum_page);
    spectrum_layout->setContentsMargins(8, 8, 8, 8);
    auto* spectrum_controls = new QHBoxLayout();
    spectrum_controls->addWidget(new QLabel(tr("Spectrum"), spectrum_page));
    spectrum_kind_ = new QComboBox(spectrum_page);
    spectrum_kind_->addItem(tr("FFT magnitude"), static_cast<int>(SpectrumKind::Fft));
    spectrum_kind_->addItem(tr("One-sided amplitude"), static_cast<int>(SpectrumKind::Amplitude));
    spectrum_kind_->addItem(tr("Fourier amplitude (FAS)"), static_cast<int>(SpectrumKind::Fas));
    spectrum_kind_->addItem(tr("Power spectral density (Welch)"), static_cast<int>(SpectrumKind::Psd));
    spectrum_controls->addWidget(spectrum_kind_);
    auto* log_frequency = new QCheckBox(tr("Log frequency"), spectrum_page);
    auto* log_value = new QCheckBox(tr("Log value"), spectrum_page);
    spectrum_controls->addWidget(log_frequency);
    spectrum_controls->addWidget(log_value);
    spectrum_controls->addStretch(1);
    spectrum_layout->addLayout(spectrum_controls);
    spectrum_plot_ = new AnalysisPlot(spectrum_page);
    spectrum_plot_->set_empty_text(tr("Run the processing to compare the spectra."));
    spectrum_plot_second_ = new AnalysisPlot(spectrum_page);
    spectrum_plot_second_->set_empty_text(tr("The processed spectrum is shown here when its units differ."));
    spectrum_plot_second_->hide();
    spectrum_layout->addWidget(spectrum_plot_, 1);
    spectrum_layout->addWidget(spectrum_plot_second_, 1);
    tabs_->addTab(spectrum_page, tr("Spectrum"));

    auto* summary_page = new QWidget(tabs_);
    auto* summary_layout = new QVBoxLayout(summary_page);
    summary_label_ = new QLabel(summary_page);
    summary_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    summary_label_->setWordWrap(true);
    summary_layout->addWidget(summary_label_);
    summary_layout->addWidget(new QLabel(tr("Diagnostics"), summary_page));
    diagnostics_ = new QPlainTextEdit(summary_page);
    diagnostics_->setReadOnly(true);
    diagnostics_->setMinimumHeight(120);
    summary_layout->addWidget(diagnostics_, 1);
    tabs_->addTab(summary_page, tr("Summary"));
    right->addWidget(tabs_, 1);
    body->addLayout(right, 1);

    auto* footer = new QHBoxLayout();
    status_ = new QLabel(this);
    footer->addWidget(status_, 1);
    image_button_ = new QPushButton(tr("Save image…"), this);
    analyze_button_ = new QPushButton(tr("Analyze processed…"), this);
    export_button_ = new QPushButton(tr("Export processed…"), this);
    cancel_button_ = new QPushButton(tr("Cancel calculation"), this);
    process_button_ = new QPushButton(tr("Process"), this);
    process_button_->setDefault(true);
    auto* close = new QPushButton(tr("Close"), this);
    footer->addWidget(image_button_);
    footer->addWidget(analyze_button_);
    footer->addWidget(export_button_);
    footer->addWidget(cancel_button_);
    footer->addWidget(process_button_);
    footer->addWidget(close);
    root->addLayout(footer);

    connect(channel_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        channel_ = static_cast<std::size_t>(index) + 1;
        // The result belongs to the selected processing channels, not to the
        // viewed one, so switching the view never discards it.
        refresh_processed_view();
        reset_spectrum_cache();
        refresh_time_plot();
        refresh_summary();
        update_actions();
    });
    const auto reload_selection = [this]() {
        selected_channels_.clear();
        for (int row = 0; row < selection_->count(); ++row)
            if (selection_->item(row)->checkState() == Qt::Checked)
                selected_channels_.push_back(static_cast<std::size_t>(row) + 1);
        invalidate_result();
        refresh_selection_list();
        update_actions();
    };
    connect(selection_, &QListWidget::itemChanged, this, [this, reload_selection](QListWidgetItem*) {
        reload_selection();
    });
    connect(all_channels, &QPushButton::clicked, this, [this]() {
        selected_channels_.clear();
        for (std::size_t index = 1; index <= data_->traces.size(); ++index)
            selected_channels_.push_back(index);
        refresh_selection_list();
        invalidate_result();
    });
    connect(no_channels, &QPushButton::clicked, this, [this]() {
        selected_channels_.clear();
        refresh_selection_list();
        invalidate_result();
    });
    connect(steps_, &QListWidget::itemSelectionChanged, this, [this]() { update_actions(); });
    connect(steps_, &QListWidget::itemDoubleClicked, this, [this]() { edit_selected(); });
    connect(edit_button_, &QPushButton::clicked, this, [this]() { edit_selected(); });
    connect(remove_button_, &QPushButton::clicked, this, [this]() { remove_selected(); });
    connect(up_button_, &QPushButton::clicked, this, [this]() { move_selected(-1); });
    connect(down_button_, &QPushButton::clicked, this, [this]() { move_selected(1); });
    connect(load, &QPushButton::clicked, this, [this]() { load_recipe(); });
    connect(save, &QPushButton::clicked, this, [this]() { save_recipe(); });
    connect(process_button_, &QPushButton::clicked, this, [this]() { start_processing(); });
    connect(cancel_button_, &QPushButton::clicked, this, [this]() { cancel_processing(); });
    connect(export_button_, &QPushButton::clicked, this, [this]() { export_processed(); });
    connect(analyze_button_, &QPushButton::clicked, this, [this]() { analyze_processed(); });
    connect(image_button_, &QPushButton::clicked, this, [this]() { save_image(); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(spectrum_kind_, &QComboBox::currentIndexChanged, this, [this]() {
        reset_spectrum_cache();
        if (tabs_->currentWidget() == spectrum_page_)
            ensure_spectra();
        refresh_spectrum_plots();
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) {
        if (tabs_->currentWidget() == spectrum_page_)
            ensure_spectra();
    });
    connect(log_frequency, &QCheckBox::toggled, this, [this, log_frequency](bool checked) {
        bool applied = spectrum_plot_->set_log_x(checked);
        if (spectrum_plot_second_->isVisible())
            applied = spectrum_plot_second_->set_log_x(checked) && applied;
        if (!applied)
            log_frequency->setChecked(false);
    });
    connect(log_value, &QCheckBox::toggled, this, [this, log_value](bool checked) {
        bool applied = spectrum_plot_->set_log_y(checked);
        if (spectrum_plot_second_->isVisible())
            applied = spectrum_plot_second_->set_log_y(checked) && applied;
        if (!applied)
            log_value->setChecked(false);
    });
}

void ProcessingDialog::reload_channels() {
    const QSignalBlocker blocker(channel_box_);
    channel_box_->clear();
    for (std::size_t index = 1; index <= data_->traces.size(); ++index)
        channel_box_->addItem(channel_text(*data_, index));
    channel_box_->setCurrentIndex(static_cast<int>(channel_ - 1));
    if (selected_channels_.empty())
        selected_channels_ = {channel_};
    refresh_selection_list();
}

void ProcessingDialog::refresh_selection_list() {
    if (selection_ == nullptr)
        return;
    const QSignalBlocker blocker(selection_);
    selection_->clear();
    for (std::size_t index = 1; index <= data_->traces.size(); ++index) {
        auto* item = new QListWidgetItem(channel_text(*data_, index), selection_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        const bool checked = std::find(selected_channels_.begin(), selected_channels_.end(), index) !=
                             selected_channels_.end();
        item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    }
}

void ProcessingDialog::refresh_processed_view() {
    result_.reset();
    if (batch_result_ && batch_result_->state == ProcessingState::Succeeded) {
        for (const ProcessingTrace& trace : batch_result_->traces) {
            if (trace.source_channel != channel_)
                continue;
            result_ = ProcessingResult{batch_result_->state, trace, batch_result_->diagnostics};
            break;
        }
    } else if (batch_result_) {
        result_ = ProcessingResult{batch_result_->state, std::nullopt, batch_result_->diagnostics};
    }
}

void ProcessingDialog::refresh_step_list() {
    const std::optional<std::size_t> selected = selected_step();
    steps_->clear();
    for (std::size_t index = 0; index < operations_.size(); ++index) {
        QString text = tr("%1. %2").arg(index + 1).arg(describe_operation(operations_[index]));
        if (index == operations_.size() - 1)
            text += tr(" (runs last)");
        steps_->addItem(text);
    }
    if (selected && *selected < steps_->count())
        steps_->setCurrentRow(static_cast<int>(*selected));
    update_actions();
}

QString ProcessingDialog::describe_operation(const ProcessingOperation& operation) const {
    return std::visit(
        [](const auto& value) -> QString {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, CropOptions>) {
                if (value.start_seconds)
                    return ProcessingDialog::tr("Crop %1 – %2 s").arg(number(*value.start_seconds, 6), number(*value.end_seconds, 6));
                if (value.first_sample)
                    return ProcessingDialog::tr("Crop samples %1 – %2").arg(*value.first_sample).arg(*value.last_sample);
                return ProcessingDialog::tr("Crop (no range)");
            } else if constexpr (std::is_same_v<T, DetrendOptions>) {
                return value.order == 0 ? ProcessingDialog::tr("Remove mean (constant detrend)")
                                        : ProcessingDialog::tr("Detrend: linear");
            } else if constexpr (std::is_same_v<T, ButterworthOptions>) {
                return ProcessingDialog::tr("%1, order %2, %3 – %4 Hz%5")
                    .arg(QString::fromUtf8(name(value.mode).data()))
                    .arg(value.order)
                    .arg(number(value.low_hz, 4), number(value.high_hz, 4))
                    .arg(value.zero_phase ? ProcessingDialog::tr(", zero phase") : QString());
            } else if constexpr (std::is_same_v<T, IntegrationOptions>) {
                return ProcessingDialog::tr("Integrate (trapezoid, initial %1)").arg(number(value.initial_value, 6));
            } else if constexpr (std::is_same_v<T, DifferentiationOptions>) {
                return ProcessingDialog::tr("Differentiate (central difference)");
            } else {
                return ProcessingDialog::tr("Resample to %1 Hz (linear)").arg(number(value.target_sampling_rate_hz, 6));
            }
        },
        operation);
}

std::optional<std::size_t> ProcessingDialog::selected_step() const {
    const int row = steps_->currentRow();
    if (row < 0 || static_cast<std::size_t>(row) >= operations_.size())
        return std::nullopt;
    return static_cast<std::size_t>(row);
}

void ProcessingDialog::edit_selected() {
    const std::optional<std::size_t> index = selected_step();
    if (!index)
        return;
    ProcessingOperation& operation = operations_[*index];
    bool edited = false;
    std::visit(
        [&](auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, CropOptions>)
                edited = edit_crop(this, value, false);
            else if constexpr (std::is_same_v<T, DetrendOptions>)
                edited = edit_detrend(this, value);
            else if constexpr (std::is_same_v<T, ButterworthOptions>)
                edited = edit_filter(this, value);
            else if constexpr (std::is_same_v<T, IntegrationOptions>)
                edited = edit_integration(this, value, QStringLiteral("m"));
            else if constexpr (std::is_same_v<T, ResampleOptions>)
                edited = edit_resample(this, value);
            else
                edited = true;
        },
        operation);
    if (edited) {
        refresh_step_list();
        invalidate_result();
    }
}

void ProcessingDialog::remove_selected() {
    const std::optional<std::size_t> index = selected_step();
    if (!index)
        return;
    operations_.erase(operations_.begin() + static_cast<std::ptrdiff_t>(*index));
    refresh_step_list();
    invalidate_result();
}

void ProcessingDialog::move_selected(int delta) {
    const std::optional<std::size_t> index = selected_step();
    if (!index)
        return;
    const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(*index) + delta;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(operations_.size()))
        return;
    std::swap(operations_[*index], operations_[static_cast<std::size_t>(target)]);
    refresh_step_list();
    steps_->setCurrentRow(static_cast<int>(target));
    invalidate_result();
}

void ProcessingDialog::load_recipe() {
    const QString file = QFileDialog::getOpenFileName(this, tr("Load processing recipe"), QString(),
                                                      tr("Processing recipe (*.json);;All files (*)"));
    if (file.isEmpty())
        return;
    const RecipeResult loaded = load_processing_recipe(path_from_utf8(file.toUtf8()));
    if (has_errors(loaded.diagnostics)) {
        QStringList lines;
        for (const Diagnostic& diagnostic : loaded.diagnostics)
            lines << QString::fromStdString(describe(diagnostic));
        QMessageBox::warning(this, tr("Cannot load recipe"), lines.join(QLatin1Char('\n')));
        return;
    }
    operations_ = loaded.recipe.operations;
    refresh_step_list();
    invalidate_result();
    status_->setText(tr("Loaded %1 step(s) from %2.").arg(operations_.size()).arg(QFileInfo(file).fileName()));
}

void ProcessingDialog::save_recipe() {
    if (operations_.empty())
        return;
    QString file = QFileDialog::getSaveFileName(this, tr("Save processing recipe"),
                                                QString::fromStdString(path_to_utf8(source_.parent_path())),
                                                tr("Processing recipe (*.json)"));
    if (file.isEmpty())
        return;
    if (!file.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
        file += QStringLiteral(".json");
    const bool exists = QFileInfo::exists(file);
    if (exists && QMessageBox::question(this, tr("Replace recipe"),
                                        tr("%1 already exists. Replace it?").arg(QFileInfo(file).fileName())) !=
                      QMessageBox::Yes)
        return;
    ProcessingRecipe recipe;
    recipe.name = QFileInfo(file).completeBaseName().toStdString();
    if (recipe.name.empty())
        recipe.name = "processing";
    recipe.operations = operations_;
    const Diagnostics diagnostics = save_processing_recipe(path_from_utf8(file.toUtf8()), recipe, exists, source_);
    if (has_errors(diagnostics)) {
        QStringList lines;
        for (const Diagnostic& diagnostic : diagnostics)
            lines << QString::fromStdString(describe(diagnostic));
        QMessageBox::warning(this, tr("Cannot save recipe"), lines.join(QLatin1Char('\n')));
        return;
    }
    status_->setText(tr("Recipe saved to %1.").arg(QFileInfo(file).fileName()));
}

namespace {

CurveSeries make_curve(const Trace& trace, const QString& label, std::optional<double> offset) {
    CurveSeries curve;
    curve.label = label;
    const bool timed = trace.dt_seconds && *trace.dt_seconds > 0.0;
    const double dt = timed ? *trace.dt_seconds : 1.0;
    const double base = offset.value_or(0.0);
    curve.x.resize(trace.samples.size());
    for (std::size_t index = 0; index < trace.samples.size(); ++index)
        curve.x[index] = timed ? base + static_cast<double>(index) * dt : static_cast<double>(index + 1);
    curve.y = trace.samples;
    return curve;
}

QString trace_unit_label(const Trace& trace) {
    return ProcessingDialog::tr("%1 (%2)")
        .arg(QString::fromUtf8(name(trace.quantity).data()), QString::fromUtf8(name(trace.unit).data()));
}

bool same_dimension(const Trace& first, const Trace& second) {
    if (first.quantity != second.quantity || first.unit != second.unit)
        return false;
    const bool first_timed = first.dt_seconds && *first.dt_seconds > 0.0;
    const bool second_timed = second.dt_seconds && *second.dt_seconds > 0.0;
    if (first_timed != second_timed)
        return false;
    return !first_timed || std::abs(*first.dt_seconds - *second.dt_seconds) <=
                               1e-9 * std::max(std::abs(*first.dt_seconds), std::abs(*second.dt_seconds));
}

}  // namespace

void ProcessingDialog::refresh_time_plot() {
    const Trace* trace = current_trace();
    if (trace == nullptr)
        return;
    const bool timed = trace->dt_seconds && *trace->dt_seconds > 0.0;
    const double dt = timed ? *trace->dt_seconds : 1.0;
    const bool processed_ready =
        result_ && result_->state == ProcessingState::Succeeded && result_->trace.has_value();

    CurveSeries original = make_curve(*trace, tr("Original"), std::nullopt);
    std::optional<CurveSeries> processed;
    if (processed_ready)
        processed = make_curve(result_->trace->trace, tr("Processed"),
                               result_->trace->elapsed_offset_seconds);

    // A processed channel with another quantity (for example an integrated
    // velocity) is not comparable on one ordinate, so each curve gets its own
    // plot with its own axis and unit instead of a shared but misleading scale.
    const bool shared = processed_ready && same_dimension(*trace, result_->trace->trace);
    if (shared) {
        std::vector<CurveSeries> series;
        series.push_back(std::move(original));
        series.push_back(std::move(*processed));
        time_plot_->set_axis_titles(timed ? tr("Time (s)") : tr("Sample index"), trace_unit_label(*trace));
        time_plot_->set_minimum_spans(timed ? 5.0 * dt : 5.0, 0.0);
        time_plot_->set_series(std::move(series));
        time_plot_->reset_view();
        time_plot_->show();
        time_plot_second_->hide();
        return;
    }

    time_plot_->set_axis_titles(timed ? tr("Time (s)") : tr("Sample index"), trace_unit_label(*trace));
    time_plot_->set_minimum_spans(timed ? 5.0 * dt : 5.0, 0.0);
    time_plot_->set_series({std::move(original)});
    time_plot_->reset_view();
    if (processed_ready) {
        const Trace& processed_trace = result_->trace->trace;
        const bool processed_timed = processed_trace.dt_seconds && *processed_trace.dt_seconds > 0.0;
        time_plot_second_->set_axis_titles(processed_timed ? tr("Time (s)") : tr("Sample index"),
                                           trace_unit_label(processed_trace));
        time_plot_second_->set_minimum_spans(
            processed_timed ? 5.0 * *processed_trace.dt_seconds : 5.0, 0.0);
        time_plot_second_->set_series({std::move(*processed)});
        time_plot_second_->reset_view();
        time_plot_second_->show();
    } else {
        time_plot_second_->hide();
    }
}

QString ProcessingDialog::spectrum_signature() const {
    const auto kind = static_cast<SpectrumKind>(spectrum_kind_->currentData().toInt());
    return QStringLiteral("%1|%2|%3").arg(static_cast<int>(kind)).arg(channel_).arg(processed_revision_);
}

void ProcessingDialog::reset_spectrum_cache() {
    if (spectrum_stop_)
        spectrum_stop_->store(true);
    spectrum_original_.reset();
    spectrum_processed_.reset();
    spectrum_key_.clear();
    spectrum_busy_ = false;
}

void ProcessingDialog::ensure_spectra() {
    if (busy_ || closing_ || spectrum_busy_)
        return;
    const Trace* trace = current_trace();
    if (trace == nullptr)
        return;
    if (!trace->dt_seconds || !(*trace->dt_seconds > 0.0)) {
        refresh_spectrum_plots();
        return;
    }
    const QString key = spectrum_signature();
    const bool processed_ready =
        result_ && result_->state == ProcessingState::Succeeded && result_->trace.has_value();
    const bool need_original = !spectrum_original_.has_value();
    const bool need_processed = processed_ready && !spectrum_processed_.has_value();
    if (key == spectrum_key_ && !need_original && !need_processed) {
        refresh_spectrum_plots();
        return;
    }
    spectrum_key_ = key;
    start_spectrum_computation();
}

void ProcessingDialog::start_spectrum_computation() {
    const Trace* trace = current_trace();
    if (trace == nullptr)
        return;
    SpectrumOptions options;
    options.kind = static_cast<SpectrumKind>(spectrum_kind_->currentData().toInt());
    options.welch = options.kind == SpectrumKind::Psd;
    options.window = options.welch ? WindowType::Hann : WindowType::Rectangular;
    options.remove_mean = options.welch;

    const Trace original = *trace;
    std::optional<Trace> processed;
    if (result_ && result_->state == ProcessingState::Succeeded && result_->trace)
        processed = result_->trace->trace;

    auto stop = std::make_shared<std::atomic<bool>>(false);
    spectrum_stop_ = stop;
    spectrum_busy_ = true;
    const QString key = spectrum_signature();
    status_->setText(tr("Computing the spectra…"));
    cancel_button_->setEnabled(true);
    update_actions();

    struct Pair {
        std::optional<Spectrum> original;
        std::optional<Spectrum> processed;
        bool cancelled{};
    };
    run_background(
        this,
        [original, processed, options, stop, key]() {
            Pair pair;
            const auto compute = [&](const Trace& trace) -> std::optional<Spectrum> {
                if (!trace.dt_seconds || !(*trace.dt_seconds > 0.0))
                    return std::nullopt;
                SpectrumOptions side = options;
                side.stop = [flag = stop]() { return flag->load(); };
                Diagnostics diagnostics;
                Spectrum spectrum = calculate_spectrum(trace, side, diagnostics);
                if (!spectrum.available)
                    return std::nullopt;
                return spectrum;
            };
            pair.original = compute(original);
            if (processed && !stop->load())
                pair.processed = compute(*processed);
            pair.cancelled = stop->load();
            (void)key;
            return pair;
        },
        [this, key](const TaskResult<Pair>& task) {
            if (key != spectrum_key_)
                return;
            spectrum_busy_ = false;
            if (!task.error.isEmpty()) {
                spectrum_original_.reset();
                spectrum_processed_.reset();
                status_->setText(tr("The spectra could not be computed."));
                refresh_spectrum_plots();
                update_actions();
                return;
            }
            const Pair& pair = *task.value;
            if (pair.cancelled) {
                spectrum_original_.reset();
                spectrum_processed_.reset();
                status_->setText(tr("Spectrum computation cancelled."));
            } else {
                spectrum_original_ = pair.original;
                spectrum_processed_ = pair.processed;
                status_->setText(tr("Spectra ready."));
            }
            refresh_spectrum_plots();
            update_actions();
            if (closing_ && !busy_) {
                closing_ = false;
                QDialog::reject();
            }
        });
}

void ProcessingDialog::refresh_spectrum_plots() {
    const Trace* trace = current_trace();
    if (trace == nullptr)
        return;
    if (!trace->dt_seconds || !(*trace->dt_seconds > 0.0)) {
        spectrum_plot_->set_empty_text(tr("A spectrum needs a known sampling interval."));
        spectrum_plot_->set_series({});
        spectrum_plot_->show();
        spectrum_plot_second_->hide();
        return;
    }
    if (!spectrum_original_ && !spectrum_busy_) {
        spectrum_plot_->set_empty_text(tr("Open this page to compute the original and processed spectra."));
        spectrum_plot_->set_series({});
        spectrum_plot_->show();
        spectrum_plot_second_->hide();
        return;
    }
    if (!spectrum_original_ && spectrum_busy_) {
        spectrum_plot_->set_empty_text(tr("Computing the spectra…"));
        spectrum_plot_->set_series({});
        spectrum_plot_->show();
        spectrum_plot_second_->hide();
        return;
    }

    const bool comparable = spectrum_original_ && spectrum_processed_ &&
                            spectrum_original_->unit_text == spectrum_processed_->unit_text;
    std::vector<CurveSeries> merged;
    if (spectrum_original_) {
        CurveSeries curve;
        curve.label = tr("Original");
        curve.x = spectrum_original_->frequency_hz;
        curve.y = spectrum_original_->value;
        merged.push_back(std::move(curve));
    }
    if (comparable) {
        CurveSeries curve;
        curve.label = tr("Processed");
        curve.x = spectrum_processed_->frequency_hz;
        curve.y = spectrum_processed_->value;
        merged.push_back(std::move(curve));
    }

    const auto title = [](const Spectrum& spectrum) {
        return QString::fromStdString(spectrum.unit_text);
    };
    const auto minimum = [](const Spectrum& spectrum) {
        return spectrum.frequency_resolution_hz ? 5.0 * *spectrum.frequency_resolution_hz : 0.0;
    };
    spectrum_plot_->set_axis_titles(tr("Frequency (Hz)"), title(*spectrum_original_));
    spectrum_plot_->set_minimum_spans(minimum(*spectrum_original_), 0.0);
    spectrum_plot_->set_series(std::move(merged));
    spectrum_plot_->reset_view();
    spectrum_plot_->show();

    if (spectrum_processed_ && !comparable) {
        CurveSeries curve;
        curve.label = tr("Processed");
        curve.x = spectrum_processed_->frequency_hz;
        curve.y = spectrum_processed_->value;
        spectrum_plot_second_->set_axis_titles(tr("Frequency (Hz)"), title(*spectrum_processed_));
        spectrum_plot_second_->set_minimum_spans(minimum(*spectrum_processed_), 0.0);
        spectrum_plot_second_->set_series({std::move(curve)});
        spectrum_plot_second_->reset_view();
        spectrum_plot_second_->show();
    } else {
        spectrum_plot_second_->hide();
    }
}

void ProcessingDialog::refresh_summary() {
    const Trace* trace = current_trace();
    if (trace == nullptr) {
        summary_label_->clear();
        diagnostics_->clear();
        return;
    }
    QStringList lines;
    lines << tr("Channel: %1").arg(channel_text(*data_, channel_));
    lines << tr("Samples: %1").arg(trace->samples.size());
    lines << tr("Sampling interval: %1 s")
                 .arg(trace->dt_seconds ? number(*trace->dt_seconds, 6) : tr("unknown"));
    const QString source_text = trace->start_time
                                    ? QString::fromStdString(timestamp(*trace->start_time))
                                    : (trace->relative_start_seconds ? tr("%1 s after the record origin").arg(number(*trace->relative_start_seconds, 6))
                                                                     : tr("unknown"));
    lines << tr("First sample: %1").arg(source_text);
    if (result_ && result_->trace) {
        const Trace& processed = result_->trace->trace;
        lines << tr("Processed samples: %1").arg(processed.samples.size());
        lines << tr("Processed interval: %1 s")
                     .arg(processed.dt_seconds ? number(*processed.dt_seconds, 6) : tr("unknown"));
        lines << tr("Processed quantity: %1 (%2)")
                     .arg(QString::fromUtf8(name(processed.quantity).data()), QString::fromUtf8(name(processed.unit).data()));
        if (result_->trace->elapsed_offset_seconds)
            lines << tr("Elapsed offset: %1 s").arg(number(*result_->trace->elapsed_offset_seconds, 6));
        if (result_->trace->resample_end_shift_seconds)
            lines << tr("End time shift after resampling: %1 s")
                         .arg(number(*result_->trace->resample_end_shift_seconds, 9));
        lines << tr("Steps executed: %1").arg(result_->trace->steps.size());
    } else {
        lines << tr("No processed result yet.");
    }
    summary_label_->setText(lines.join(QLatin1Char('\n')));

    QStringList details;
    for (const Diagnostic& diagnostic : result_ ? result_->diagnostics : Diagnostics{})
        details << QString::fromStdString(describe(diagnostic));
    diagnostics_->setPlainText(details.join(QLatin1Char('\n')));
}

void ProcessingDialog::invalidate_result() {
    if (busy_)
        return;
    if (result_) {
        result_.reset();
        ++processed_revision_;
        reset_spectrum_cache();
        status_->setText(tr("Steps changed; run the processing again."));
    }
    refresh_time_plot();
    refresh_spectrum_plots();
    refresh_summary();
    update_actions();
}

void ProcessingDialog::start_processing() {
    if (busy_ || operations_.empty())
        return;
    const Trace* trace = current_trace();
    if (trace == nullptr)
        return;
    if (selected_channels_.empty()) {
        status_->setText(tr("Select at least one channel to process."));
        return;
    }
    ProcessingRequest request;
    request.recipe.name = "custom";
    request.recipe.operations = operations_;
    request.channels = selected_channels_;
    stop_ = std::make_shared<std::atomic<bool>>(false);
    request.stop = [flag = stop_]() { return flag->load(); };
    const unsigned generation = ++generation_;
    const std::shared_ptr<const FileData> data = data_;
    set_busy(true);
    status_->setText(tr("Processing %1 channel(s)…").arg(selected_channels_.size()));
    run_background(
        this,
        [data, request]() { return process_file(*data, request); },
        [this, generation](const TaskResult<FileProcessingResult>& task) {
            if (generation != generation_)
                return;
            set_busy(false);
            if (!task.error.isEmpty()) {
                status_->setText(tr("Processing failed."));
                QMessageBox::warning(this, tr("Processing failed"), task.error);
                return;
            }
            const FileProcessingResult& result = *task.value;
            batch_result_ = result;
            if (result.state != ProcessingState::Succeeded || result.traces.empty()) {
                result_ = ProcessingResult{result.state, std::nullopt, result.diagnostics};
                QStringList lines;
                for (const Diagnostic& diagnostic : result.diagnostics)
                    lines << QString::fromStdString(describe(diagnostic));
                status_->setText(tr("Processing did not produce a channel."));
                diagnostics_->setPlainText(lines.join(QLatin1Char('\n')));
                refresh_summary();
                update_actions();
                return;
            }
            refresh_processed_view();
            ++processed_revision_;
            reset_spectrum_cache();
            if (result_->trace) {
                status_->setText(tr("Processed %1 channel(s); the viewed channel has %2 samples in %3 step(s).")
                                     .arg(result.traces.size())
                                     .arg(result_->trace->trace.samples.size())
                                     .arg(result_->trace->steps.size()));
            } else {
                status_->setText(tr("Processed %1 channel(s); the viewed channel is not part of the result.")
                                     .arg(result.traces.size()));
            }
            if (closing_) {
                closing_ = false;
                QDialog::reject();
                return;
            }
            refresh_time_plot();
            reset_spectrum_cache();
            refresh_spectrum_plots();
            refresh_summary();
            update_actions();
        });
}

void ProcessingDialog::cancel_processing() {
    bool requested = false;
    if (spectrum_busy_ && spectrum_stop_) {
        spectrum_stop_->store(true);
        requested = true;
    }
    if (busy_ && stop_) {
        stop_->store(true);
        requested = true;
    }
    if (!requested)
        return;
    cancel_button_->setEnabled(false);
    status_->setText(tr("Cancelling the calculation…"));
}

void ProcessingDialog::export_processed() {
    if (!result_ || result_->state != ProcessingState::Succeeded || !result_->trace)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Export processed channel"));
    auto* layout = new QFormLayout(&dialog);
    auto* format = new QComboBox(&dialog);
    WriteOptions writer;
    for (const FormatInfo& info : formats()) {
        if (!info.writable)
            continue;
        const QString label = tr("%1 · %2").arg(QString::fromUtf8(info.name.data()).toUpper(),
                                                QString::fromUtf8(info.extension.data()));
        format->addItem(label, static_cast<int>(info.id));
    }
    format->setCurrentIndex(std::max(0, format->findData(static_cast<int>(FormatId::Csv))));
    writer.format = static_cast<FormatId>(format->currentData().toInt());
    auto* choose = new QPushButton(tr("Format options…"), &dialog);
    layout->addRow(tr("Target format"), format);
    layout->addRow(QString(), choose);
    auto* channels = new QListWidget(&dialog);
    channels->setMaximumHeight(120);
    if (batch_result_) {
        for (const ProcessingTrace& trace : batch_result_->traces) {
            auto* item = new QListWidgetItem(
                tr("%1 — %2 samples, %3")
                    .arg(channel_text(*data_, trace.source_channel))
                    .arg(trace.trace.samples.size())
                    .arg(QString::fromUtf8(name(trace.trace.quantity).data())),
                channels);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Checked);
        }
    }
    layout->addRow(tr("Channels"), channels);
    auto* path = new QLineEdit(&dialog);
    path->setText(QString::fromStdString(path_to_utf8(
        source_.parent_path() / (source_.stem().string() + "_processed.csv"))));
    auto* browse = new QPushButton(tr("Browse…"), &dialog);
    auto* path_row = new QHBoxLayout();
    path_row->addWidget(path, 1);
    path_row->addWidget(browse);
    layout->addRow(tr("Output file"), path_row);
    auto* overwrite = new QCheckBox(tr("Replace an existing output file"), &dialog);
    layout->addRow(overwrite);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(browse, &QPushButton::clicked, &dialog, [&]() {
        const QString file = QFileDialog::getSaveFileName(&dialog, tr("Export processed channel"), path->text());
        if (!file.isEmpty())
            path->setText(file);
    });
    connect(choose, &QPushButton::clicked, &dialog, [&]() { choose_writer_options(writer, &dialog); });
    connect(format, &QComboBox::currentIndexChanged, &dialog, [&]() {
        writer = WriteOptions{};
        writer.format = static_cast<FormatId>(format->currentData().toInt());
    });
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (path->text().isEmpty())
        return;
    std::vector<std::size_t> channels_to_write;
    for (int row = 0; row < channels->count(); ++row) {
        if (channels->item(row)->checkState() != Qt::Checked)
            continue;
        const std::size_t source_channel = batch_result_->traces[static_cast<std::size_t>(row)].source_channel;
        channels_to_write.push_back(source_channel);
    }
    if (channels_to_write.empty()) {
        QMessageBox::information(this, tr("Export processed channels"),
                                 tr("Select at least one channel to export."));
        return;
    }

    FileData output;
    output.source_format = data_->source_format;
    for (const ProcessingTrace& trace : batch_result_->traces)
        output.traces.push_back(trace.trace);
    ExportOptions options;
    options.channels = channels_to_write;
    options.writer = writer;
    options.output = path_from_utf8(path->text().toUtf8());
    options.overwrite = overwrite->isChecked();
    if (!options.overwrite && std::filesystem::exists(options.output)) {
        if (QMessageBox::question(this, tr("Replace file"),
                                  tr("%1 already exists. Replace it?").arg(path->text())) != QMessageBox::Yes)
            return;
        options.overwrite = true;
    }
    const ExportResult result = export_file(output, source_, options);
    QStringList lines;
    for (const Diagnostic& diagnostic : result.diagnostics)
        lines << QString::fromStdString(describe(diagnostic));
    if (result.written.empty()) {
        status_->setText(tr("The processed channel was not written."));
        QMessageBox::warning(this, tr("Export failed"), lines.isEmpty() ? tr("No output file was written.") : lines.join(QLatin1Char('\n')));
        return;
    }
    status_->setText(tr("Wrote %1.").arg(QString::fromStdString(path_to_utf8(result.written.front()))));
    if (!lines.isEmpty())
        QMessageBox::information(this, tr("Exported with warnings"), lines.join(QLatin1Char('\n')));
}

void ProcessingDialog::analyze_processed() {
    if (!result_ || result_->state != ProcessingState::Succeeded || !result_->trace)
        return;
    FileData data;
    data.source_format = data_->source_format;
    data.traces = {result_->trace->trace};
    auto* dialog = new AnalysisDialog(std::move(data), source_, 1, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
}

void ProcessingDialog::save_image() {
    AnalysisPlot* plot = tabs_->currentIndex() == 1 ? spectrum_plot_ : time_plot_;
    QString file = QFileDialog::getSaveFileName(this, tr("Save plot"), QString::fromStdString(path_to_utf8(source_.parent_path())),
                                                tr("PNG image (*.png)"));
    if (file.isEmpty())
        return;
    if (!file.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive))
        file += QStringLiteral(".png");
    QByteArray buffer;
    QBuffer device(&buffer);
    device.open(QIODevice::WriteOnly);
    if (!plot->grab().save(&device, "PNG")) {
        QMessageBox::warning(this, tr("Cannot save image"), tr("The image could not be encoded."));
        return;
    }
    const bool exists = QFileInfo::exists(file);
    if (exists && QMessageBox::question(this, tr("Replace image"),
                                        tr("%1 already exists. Replace it?").arg(QFileInfo(file).fileName())) !=
                      QMessageBox::Yes)
        return;
    Diagnostics diagnostics;
    detail::save_bytes_file(path_from_utf8(file.toUtf8()),
                    std::span<const std::byte>(reinterpret_cast<const std::byte*>(buffer.constData()),
                                               static_cast<std::size_t>(buffer.size())),
                    exists, source_, diagnostics);
    if (has_errors(diagnostics)) {
        QStringList lines;
        for (const Diagnostic& diagnostic : diagnostics)
            lines << QString::fromStdString(describe(diagnostic));
        QMessageBox::warning(this, tr("Cannot save image"), lines.join(QLatin1Char('\n')));
        return;
    }
    status_->setText(tr("Image saved to %1.").arg(QFileInfo(file).fileName()));
}

void ProcessingDialog::set_busy(bool busy) {
    busy_ = busy;
    channel_box_->setEnabled(!busy);
    steps_->setEnabled(!busy);
    tabs_->setEnabled(!busy);
    process_button_->setEnabled(!busy && !operations_.empty());
    cancel_button_->setEnabled(busy);
    update_actions();
}

void ProcessingDialog::update_actions() {
    const bool has_selection = selected_step().has_value();
    edit_button_->setEnabled(!busy_ && has_selection);
    remove_button_->setEnabled(!busy_ && has_selection);
    up_button_->setEnabled(!busy_ && has_selection);
    down_button_->setEnabled(!busy_ && has_selection);
    process_button_->setEnabled(!busy_ && !operations_.empty());
    cancel_button_->setEnabled(busy_);
    const bool ready = !busy_ && result_ && result_->state == ProcessingState::Succeeded && result_->trace;
    const bool have_result =
        !busy_ && batch_result_ && batch_result_->state == ProcessingState::Succeeded && !batch_result_->traces.empty();
    export_button_->setEnabled(have_result);
    analyze_button_->setEnabled(ready);
    image_button_->setEnabled(!busy_);
}

void ProcessingDialog::closeEvent(QCloseEvent* event) {
    if (busy_ || spectrum_busy_) {
        event->ignore();
        closing_ = true;
        cancel_processing();
        status_->setText(tr("Cancelling the calculation before closing…"));
        return;
    }
    QDialog::closeEvent(event);
}

void ProcessingDialog::reject() {
    if (busy_ || spectrum_busy_) {
        closing_ = true;
        cancel_processing();
        return;
    }
    QDialog::reject();
}

}  // namespace gmtools::gui
