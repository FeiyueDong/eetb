#include "processing_dialog.hpp"

#include "background_task.hpp"
#include "export_options.hpp"
#include "processing/result_io.hpp"
#include "ui_helpers.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>

#include <algorithm>

namespace gmtools::gui {

void ProcessingDialog::export_processed() {
    if (busy_ || closing_ || !batch_result_ || batch_result_->state != ProcessingState::Succeeded)
        return;
    const auto result = batch_result_;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Export processed channels"));
    QFormLayout form(&dialog);
    QComboBox format(&dialog);
    const auto known = formats();
    for (const auto& info : known) {
        if (info.writable)
            format.addItem(tr("%1 · %2").arg(as_text(info.name).toUpper(), as_text(info.extension)),
                           static_cast<int>(info.id));
    }
    format.setCurrentIndex(format.findData(static_cast<int>(FormatId::Csv)));
    const auto selected_format = [&] { return static_cast<FormatId>(format.currentData().toInt()); };
    WriteOptions writer;
    writer.format = selected_format();
    writer.text_header = TextHeader::Metadata;
    QPushButton choose(tr("Format options…"), &dialog);
    form.addRow(tr("Target format"), &format);
    form.addRow(&choose);

    QListWidget channels(&dialog);
    channels.setMaximumHeight(120);
    for (const auto& trace : result->traces) {
        auto* item = new QListWidgetItem(
            tr("%1 — %2 samples, %3")
                .arg(trace_title(trace.trace, trace.source_channel)).arg(trace.trace.samples.size())
                .arg(as_text(name(trace.trace.quantity))),
            &channels);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
    }
    form.addRow(tr("Channels"), &channels);

    QLineEdit path(&dialog);
    QPushButton browse(tr("Browse…"), &dialog);
    auto* path_row = new QHBoxLayout();
    path_row->addWidget(&path, 1);
    path_row->addWidget(&browse);
    QLabel destination(&dialog);
    form.addRow(&destination, path_row);

    QLineEdit report_path(&dialog);
    QPushButton report_browse(tr("Browse…"), &dialog);
    auto* report_row = new QHBoxLayout();
    report_row->addWidget(&report_path, 1);
    report_row->addWidget(&report_browse);
    form.addRow(tr("Execution report (optional)"), report_row);
    QCheckBox sidecar(tr("Write a processing history sidecar for each waveform"), &dialog);
    form.addRow(&sidecar);
    QCheckBox overwrite(tr("Replace existing output files"), &dialog);
    form.addRow(&overwrite);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form.addRow(&buttons);

    const auto checked_channels = [&] {
        std::vector<std::size_t> selected;
        for (int row = 0; row < channels.count(); ++row)
            if (channels.item(row)->checkState() == Qt::Checked)
                selected.push_back(static_cast<std::size_t>(row) + 1);
        return selected;
    };
    bool directory_mode = result->traces.size() > 1;
    bool custom_path = false;
    const auto source_directory = source_.parent_path().empty() ? std::filesystem::path{"."} : source_.parent_path();
    const auto refresh_destination = [&] {
        const auto count = checked_channels().size();
        const bool multiple = count > 1;
        if (multiple != directory_mode)
            custom_path = false;
        directory_mode = multiple;
        destination.setText(multiple ? tr("Output directory") : tr("Output file"));
        if (!custom_path) {
            auto suggested = source_directory;
            if (!multiple) {
                const auto info = std::ranges::find(known, writer.format, &FormatInfo::id);
                if (info != known.end())
                    suggested /= path_from_utf8(path_to_utf8(source_.stem()) + "_processed" +
                                               std::string{info->extension});
            }
            path.setText(as_text(path_to_utf8(suggested)));
        }
        buttons.button(QDialogButtonBox::Ok)->setEnabled(count != 0 && !path.text().trimmed().isEmpty());
    };
    const auto refresh_sidecar = [&] {
        sidecar.setChecked(!is_generic_text(writer.format) || writer.text_header != TextHeader::Metadata);
    };
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(&path, &QLineEdit::textEdited, &dialog, [&](const QString&) {
        custom_path = true;
        refresh_destination();
    });
    connect(&channels, &QListWidget::itemChanged, &dialog, [&](QListWidgetItem*) { refresh_destination(); });
    connect(&browse, &QPushButton::clicked, &dialog, [&] {
        const auto chosen = directory_mode
            ? QFileDialog::getExistingDirectory(&dialog, tr("Output directory"), path.text())
            : QFileDialog::getSaveFileName(&dialog, tr("Export processed channels"), path.text(), {}, nullptr,
                                           QFileDialog::DontConfirmOverwrite);
        if (!chosen.isEmpty()) {
            path.setText(chosen);
            custom_path = true;
            refresh_destination();
        }
    });
    connect(&report_browse, &QPushButton::clicked, &dialog, [&] {
        auto chosen = QFileDialog::getSaveFileName(&dialog, tr("Execution report (optional)"),
            as_text(path_to_utf8(source_directory)), tr("JSON (*.json)"), nullptr, QFileDialog::DontConfirmOverwrite);
        if (!chosen.isEmpty()) {
            if (!chosen.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
                chosen += QStringLiteral(".json");
            report_path.setText(chosen);
        }
    });
    connect(&choose, &QPushButton::clicked, &dialog, [&] {
        if (choose_writer_options(writer, &dialog))
            refresh_sidecar();
    });
    connect(&format, &QComboBox::currentIndexChanged, &dialog, [&] {
        writer = WriteOptions{};
        writer.format = selected_format();
        if (is_generic_text(writer.format))
            writer.text_header = TextHeader::Metadata;
        refresh_destination();
        refresh_sidecar();
    });
    refresh_destination();
    refresh_sidecar();
    if (dialog.exec() != QDialog::Accepted)
        return;

    detail::ProcessingExportOptions options;
    options.overwrite = overwrite.isChecked();
    options.history_sidecar = sidecar.isChecked();
    options.waveform = ExportOptions{writer, path_from_utf8(path.text().trimmed().toUtf8()),
                                     checked_channels(), options.overwrite};
    if (!report_path.text().trimmed().isEmpty())
        options.report_path = path_from_utf8(report_path.text().trimmed().toUtf8());
    std::vector<std::filesystem::path> protected_inputs;
    if (loaded_recipe_path_)
        protected_inputs.push_back(*loaded_recipe_path_);
    set_busy(true);
    status_->setText(tr("Exporting %1 channel(s)…").arg(options.waveform->channels.size()));
    run_background(this, [result, recipe = executed_recipe_, data = data_, source = source_, options, protected_inputs] {
        return detail::export_processing_result(*result, recipe, *data, source, options, protected_inputs);
    }, [this](const TaskResult<ExportResult>& task) {
        set_busy(false);
        if (finish_closing())
            return;
        if (!task.value) {
            status_->setText(tr("Export failed"));
            QMessageBox::warning(this, tr("Export failed"), task.error);
            return;
        }
        const auto& exported = *task.value;
        const bool failed = has_errors(exported.diagnostics);
        const QString summary = failed ? tr("Export incomplete · %1 file(s) written").arg(exported.written.size())
                                       : tr("Exported %1 file(s)").arg(exported.written.size());
        status_->setText(summary);
        QMessageBox report(this);
        report.setWindowTitle(tr("Export results"));
        report.setTextFormat(Qt::PlainText);
        report.setIcon(failed ? QMessageBox::Warning : QMessageBox::Information);
        report.setText(summary);
        if (const auto issue = std::ranges::find(exported.diagnostics, Severity::Error, &Diagnostic::severity);
            issue != exported.diagnostics.end())
            report.setInformativeText(as_text(describe(*issue)));
        QStringList details;
        for (const auto& written : exported.written)
            details << as_text(path_to_utf8(written));
        if (!exported.diagnostics.empty())
            details << diagnostic_text(exported.diagnostics);
        report.setDetailedText(details.join(QLatin1Char('\n')));
        report.exec();
    });
}

} // namespace gmtools::gui
