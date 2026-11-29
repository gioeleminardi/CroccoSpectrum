#include "ui/MainWindow.h"
#include "ui/DisplayUnits.h"
#include "ui/ImportDialog.h"
#include "ui/SpectrumBankWidget.h"
#include "recording/Metadata.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDataStream>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QSysInfo>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QWheelEvent>
#include <QtTest>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace
{
rf::RecordingDescriptor toneRecording(const QString &path, const std::vector<int> &bins)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        throw std::runtime_error("Fixture write failed");
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    for (const auto bin : bins)
        for (int sample = 0; sample < 256; ++sample) {
            const double phase = 2 * std::numbers::pi * bin * sample / 256;
            stream << static_cast<qint16>(std::round(16000 * std::cos(phase)))
                   << static_cast<qint16>(std::round(16000 * std::sin(phase)));
        }
    if (stream.status() != QDataStream::Ok)
        throw std::runtime_error("Fixture write failed");
    rf::RecordingDescriptor descriptor;
    descriptor.path = path;
    descriptor.sampleRate = 256;
    return descriptor;
}

QPoint rowPosition(const rf::WaterfallPlot &plot, std::size_t row, std::size_t rows)
{
    return {100, 32 + qRound((row + 0.5) * (plot.height() - 70) / rows)};
}

QPoint waveformRowPosition(const rf::WaveformPlot &plot, std::size_t row, std::size_t rows)
{
    return {76 + qRound((row + 0.5) * (plot.width() - 100) / rows), 60};
}

void moveMouse(QWidget *plot, const QPoint &position, Qt::MouseButtons buttons = Qt::NoButton,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    QMouseEvent event(QEvent::MouseMove, position, plot->mapToGlobal(position), Qt::NoButton,
                      buttons, modifiers);
    QApplication::sendEvent(plot, &event);
}

void shiftDrag(QWidget *plot, const QPoint &from, const QPoint &to)
{
    QTest::mousePress(plot, Qt::LeftButton, Qt::ShiftModifier, from);
    moveMouse(plot, to, Qt::LeftButton, Qt::ShiftModifier);
    QTest::mouseRelease(plot, Qt::LeftButton, Qt::ShiftModifier, to);
}

QAction *findAction(const QWidget &widget, const QString &text)
{
    for (auto *action : widget.findChildren<QAction *>())
        if (action->text() == text)
            return action;
    return nullptr;
}

QStringList recentPaths(const QMenu &menu)
{
    QStringList paths;
    for (auto *action : menu.actions())
        if (action->data().isValid())
            paths.append(action->data().toString());
    return paths;
}
} // namespace

// QSignalSpy observes signals synchronously. Relay worker emissions onto the
// GUI thread first, so reading a spy cannot race its worker-thread append.
class WorkerSignals : public QObject
{
    Q_OBJECT
  public:
    explicit WorkerSignals(rf::AnalysisController &controller)
    {
        connect(&controller, &rf::AnalysisController::recordingOpened, this,
                &WorkerSignals::recordingOpened, Qt::QueuedConnection);
        connect(&controller, &rf::AnalysisController::previewReady, this,
                &WorkerSignals::previewReady, Qt::QueuedConnection);
        connect(&controller, &rf::AnalysisController::averageReady, this,
                &WorkerSignals::averageReady, Qt::QueuedConnection);
        connect(&controller, &rf::AnalysisController::waveformReady, this,
                &WorkerSignals::waveformReady, Qt::QueuedConnection);
        connect(&controller, &rf::AnalysisController::finished, this, &WorkerSignals::finished,
                Qt::QueuedConnection);
        connect(&controller, &rf::AnalysisController::failed, this, &WorkerSignals::failed,
                Qt::QueuedConnection);
        connect(&controller, &rf::AnalysisController::processingChanged, this,
                &WorkerSignals::processingChanged, Qt::QueuedConnection);
    }
  signals:
    void recordingOpened(quint64, std::shared_ptr<rf::Recording>, rf::FrameRange);
    void previewReady(quint64, std::shared_ptr<const rf::PreviewResult>);
    void averageReady(quint64, std::shared_ptr<const rf::AverageResult>);
    void waveformReady(quint64, std::shared_ptr<const rf::WaveformResult>);
    void finished(quint64, QString);
    void failed(quint64, QString);
    void processingChanged(bool);
};

class UiTests : public QObject
{
    Q_OBJECT
  private slots:
    void savedSpectrumBankWorkflow()
    {
        QTemporaryDir directory;
        rf::Preferences preferences;
        preferences.dsp.fftSize = 256;
        preferences.dsp.overlapPercent = 0;
        const auto preferencesPath = directory.filePath("preferences.json");
        rf::savePreferences(preferencesPath, preferences);
        const auto descriptor = toneRecording(directory.filePath("intervals.iq"), {8, 8, 32, 32});
        rf::MainWindow window(nullptr, preferencesPath);
        window.resize(1440, 1000);
        window.show();
        auto *bank = window.findChild<rf::SpectrumBankWidget *>();
        auto *dock = window.findChild<QDockWidget *>("spectrumBankDock");
        auto *capture = window.findChild<QPushButton *>("captureSpectrumTrace");
        auto *legend = window.findChild<QListWidget *>("spectrumBankLegend");
        auto *difference = window.findChild<QCheckBox *>("spectrumBankDifference");
        auto *details = window.findChild<QLabel *>("spectrumBankDetails");
        QVERIFY(bank && dock && capture && legend && difference && details);
        QVERIFY(!capture->isEnabled());
        findAction(window, "Saved spectrum bank")->trigger();
        QVERIFY(dock->isVisible());
        window.openRecording(descriptor, {0, 512});
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QVERIFY(!capture->isEnabled()); // Previews cannot become saved averages.
        findAction(window, "Average analysis interval")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && capture->isEnabled(), 10000);
        capture->click();
        QCOMPARE(legend->count(), 1);
        QVERIFY(legend->item(0)->flags().testFlag(Qt::ItemIsEditable));
        legend->item(0)->setText("Early interval");
        QCOMPARE(bank->traces()[0].name, QString("Early interval"));
        QCOMPARE(bank->traces()[0].average->range, (rf::FrameRange{0, 512}));
        QVERIFY(bank->traces()[0].average->maxPower.empty());
        const auto early = bank->traces()[0].average;
        window.findChild<QLineEdit *>("selectionStart")->setText("512");
        window.findChild<QLineEdit *>("selectionEnd")->setText("1024");
        window.findChild<QPushButton *>("applySelection")->click();
        QVERIFY(!capture->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.selectedRange().begin == 512, 10000);
        findAction(window, "Average analysis interval")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && capture->isEnabled(), 10000);
        capture->click();
        QCOMPARE(legend->count(), 2);
        legend->item(1)->setText("Late interval");
        QCOMPARE(bank->traces()[0].average, early); // New work cannot replace saved bins.
        QCOMPARE(bank->traces()[1].average->range, (rf::FrameRange{512, 1024}));
        QVERIFY(legend->item(0)->icon().pixmap(16, 16).toImage() !=
                legend->item(1)->icon().pixmap(16, 16).toImage());
        legend->item(0)->setSelected(true);
        legend->item(1)->setSelected(true);
        QVERIFY(difference->isEnabled());
        difference->setChecked(true);
        QVERIFY(details->text().contains("Early interval − Late interval"));
        auto *plot = bank->findChild<QWidget *>("spectrumBankPlot");
        QVERIFY(plot);
        moveMouse(plot, QPoint(plot->width() / 2, 100));
        QVERIFY(plot->toolTip().contains("(dB)"));
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QTRY_VERIFY(details->height() >= details->heightForWidth(details->width()));
            QVERIFY(dock->grab().save(screenshots + "/spectrum-bank-difference.png"));
        }
        difference->setChecked(false);
        if (!screenshots.isEmpty()) {
            QTRY_VERIFY(details->height() >= details->heightForWidth(details->width()));
            QVERIFY(dock->grab().save(screenshots + "/spectrum-bank-overlay.png"));
        }
        legend->item(0)->setCheckState(Qt::Unchecked);
        QVERIFY(!bank->traces()[0].visible);
        QVERIFY(!difference->isEnabled());
        QVERIFY(details->text().startsWith("1 / 2 traces shown"));
        legend->item(0)->setCheckState(Qt::Checked);
        QVERIFY(difference->isEnabled());
        legend->clearSelection();
        legend->setCurrentRow(0);

        const auto nativeDialogs = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restoreDialogs = qScopeGuard([nativeDialogs] {
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogs);
        });
        const auto choosePath = [&](const QString &path) {
            QTimer::singleShot(0, &window, [&, path] {
                auto *dialog = window.findChild<QFileDialog *>();
                if (dialog) {
                    dialog->selectFile(path);
                    static_cast<QDialog *>(dialog)->accept();
                }
            });
        };
        const auto tracePath = directory.filePath("early.rftrace.json");
        choosePath(tracePath);
        window.findChild<QPushButton *>("exportSpectrumTrace")->click();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(tracePath) &&
            window.findChild<QPushButton *>("importSpectrumTrace")->isEnabled(), 10000);
        QCOMPARE(rf::readSpectrumTrace(tracePath).name, QString("Early interval"));
        window.findChild<QPushButton *>("deleteSpectrumTrace")->click();
        QCOMPARE(legend->count(), 1);
        choosePath(tracePath);
        window.findChild<QPushButton *>("importSpectrumTrace")->click();
        QTRY_VERIFY_WITH_TIMEOUT(legend->count() == 2 &&
            window.findChild<QPushButton *>("importSpectrumTrace")->isEnabled(), 10000);
        QCOMPARE(bank->traces()[1].average->averagePower, early->averagePower);
        legend->item(1)->setCheckState(Qt::Unchecked);
        const auto sessionPath = directory.filePath("bank.rfsession.json");
        choosePath(sessionPath);
        findAction(window, "Save session")->trigger();
        QVERIFY(QFileInfo::exists(sessionPath));
        QCOMPARE(rf::readSession(sessionPath).spectrumBank.size(), std::size_t{2});
        window.findChild<QPushButton *>("deleteSpectrumTrace")->click();
        QCOMPARE(legend->count(), 1);
        findAction(window, "Reopen last saved session")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && legend->count() == 2, 10000);
        QCOMPARE(bank->traces()[1].name, QString("Early interval"));
        QVERIFY(!bank->traces()[1].visible);
        QVERIFY(dock->isVisible());
        auto *fft = window.findChild<QComboBox *>("fftSize");
        QVERIFY(fft);
        fft->setCurrentIndex(fft->findData(512));
        QCOMPARE(bank->traces().size(), std::size_t{2});
        QVERIFY(details->text().startsWith("0 / 2 traces shown"));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult() &&
                                    window.previewResult()->frequencies.size() == 512, 10000);
        fft->setCurrentIndex(fft->findData(256));
        QVERIFY(details->text().startsWith("1 / 2 traces shown"));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult() &&
                                    window.previewResult()->frequencies.size() == 256, 10000);
        window.openRecording(toneRecording(directory.filePath("other.iq"), {8, 8}));
        QCOMPARE(legend->count(), 0); // A different recording starts a fresh bank.
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy(), 10000);
    }
    void savedSpectrumBankSettingsCompatibility()
    {
        QTemporaryDir directory;
        const auto descriptor = toneRecording(directory.filePath("tones.iq"), {8, 8});
        rf::Recording recording(descriptor);
        rf::DspSettings dsp;
        dsp.fftSize = 256;
        auto average = rf::analyzeAverage(recording, {0, 512}, dsp, {});
        rf::SavedSpectrum trace{"A", true, descriptor, recording.identity(), dsp, average};
        rf::SpectrumBankWidget bank;
        bank.setContext(descriptor, recording.identity(), dsp);
        bank.addTrace(trace);
        trace.name = "B";
        bank.addTrace(trace);
        auto *legend = bank.findChild<QListWidget *>();
        auto *difference = bank.findChild<QCheckBox *>();
        auto *details = bank.findChild<QLabel *>();
        legend->item(0)->setSelected(true);
        legend->item(1)->setSelected(true);
        QVERIFY(difference->isEnabled());
        difference->setChecked(true);
        auto changed = dsp;
        changed.scale = rf::PowerScale::Density;
        bank.setContext(descriptor, recording.identity(), changed);
        QVERIFY(!difference->isEnabled());
        QVERIFY(!difference->isChecked());
        QVERIFY(details->text().startsWith("0 / 2 traces shown"));
        QVERIFY(legend->item(0)->toolTip().contains("Incompatible"));
        QVERIFY_EXCEPTION_THROWN(bank.addTrace(trace), std::runtime_error);
        QCOMPARE(bank.traces().size(), std::size_t{2});
        bank.setContext(descriptor, "replaced source", dsp);
        QVERIFY(details->text().startsWith("0 / 2 traces shown"));
        bank.setContext(descriptor, recording.identity(), dsp);
        QVERIFY(details->text().startsWith("2 / 2 traces shown"));
        QVERIFY(difference->isEnabled());
    }
    void absoluteFrequencyDefaultsToKnownCenter_data()
    {
        QTest::addColumn<bool>("known");
        QTest::addColumn<double>("center");
        QTest::newRow("unknown") << false << 0.0;
        QTest::newRow("zero") << true << 0.0;
        QTest::newRow("rf") << true << 1'000'000'000.0;
    }
    void absoluteFrequencyDefaultsToKnownCenter()
    {
        QFETCH(bool, known);
        QFETCH(double, center);
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.lastSession = directory.filePath("session.rfsession.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto *absolute = window.findChild<QCheckBox *>("absoluteFrequency");
        QVERIFY(absolute);
        auto descriptor = toneRecording(directory.filePath("signal.iq"), {4, 4});
        if (known)
            descriptor.centerFrequency = center;
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        window.openRecording(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(errors.count(), 0);
        QCOMPARE(absolute->isChecked(), known);
        QCOMPARE(absolute->text(), QString("Absolute frequency"));
        absolute->setChecked(false);
        auto *fft = window.findChild<QComboBox *>("fftSize");
        QVERIFY(fft);
        fft->setCurrentIndex(fft->findData(512));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QVERIFY(!absolute->isChecked());
        window.openRecording(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(absolute->isChecked(), known);
        rf::Session session;
        session.recording = descriptor;
        session.dsp = window.dspSettings();
        session.range = window.selectedRange();
        rf::saveSession(saved.lastSession, session);
        auto *reopen = findAction(window, "Reopen last saved session");
        QVERIFY(reopen);
        reopen->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(errors.count(), 0);
        QVERIFY(!absolute->isChecked());
    }
    void recentFiles()
    {
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto *menu = window.findChild<QMenu *>("recentFilesMenu");
        QVERIFY(menu);
        QVERIFY(!menu->isEnabled());
        QStringList paths;
        for (int index = 0; index < 11; ++index) {
            const auto path = directory.filePath(QString("signal-%1.iq").arg(index));
            paths.append(path);
            window.openRecording(toneRecording(path, {4, 4}));
            QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        }
        QStringList expected;
        for (int index = 10; index > 0; --index)
            expected.append(paths[index]);
        QVERIFY(menu->isEnabled());
        QCOMPARE(recentPaths(*menu), expected);
        window.openRecording(toneRecording(paths[3], {4, 4}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(recentPaths(*menu).first(), paths[3]);
        QCOMPARE(recentPaths(*menu).size(), 10);
        QCOMPARE(recentPaths(*menu).count(paths[3]), 1);
        expected = recentPaths(*menu);
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = window.findChild<rf::ImportDialog *>())
                dialog->reject();
        });
        menu->actions()[2]->trigger();
        QCOMPARE(recentPaths(*menu), expected);
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        rf::RecordingDescriptor missing;
        missing.path = directory.filePath("missing.iq");
        window.openRecording(missing);
        QTRY_COMPARE_WITH_TIMEOUT(errors.count(), 1, 5000);
        QVERIFY(!window.isBusy());
        QCOMPARE(recentPaths(*menu), expected);
        const auto reopenedPath = menu->actions()[2]->data().toString();
        QString reviewedPath;
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = window.findChild<rf::ImportDialog *>()) {
                reviewedPath = dialog->descriptor().path;
                dialog->accept();
            }
        });
        menu->actions()[2]->trigger();
        QCOMPARE(reviewedPath, reopenedPath);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(recentPaths(*menu).first(), reopenedPath);
        QCOMPARE(recentPaths(*menu).size(), 10);
        expected = recentPaths(*menu);
        window.close();
        QCOMPARE(rf::readPreferences(preferences).recentFiles, expected);
        rf::MainWindow restored(nullptr, preferences);
        restored.show();
        auto *restoredMenu = restored.findChild<QMenu *>("recentFilesMenu");
        QVERIFY(restoredMenu && restoredMenu->isEnabled());
        QCOMPARE(recentPaths(*restoredMenu), expected);
        auto *clear = findAction(restored, "Clear recent files");
        QVERIFY(clear);
        clear->trigger();
        QVERIFY(!restoredMenu->isEnabled());
        QVERIFY(recentPaths(*restoredMenu).isEmpty());
        restored.close();
        QVERIFY(rf::readPreferences(preferences).recentFiles.isEmpty());
    }
    void recentMetadataAndSessions()
    {
        QTemporaryDir directory;
        auto descriptor = toneRecording(directory.filePath("signal.iq"), {4, 4});
        descriptor.centerFrequency = 1'000'000'000;
        const auto metadataPath = directory.filePath("signal.rfmeta.json");
        rf::writeJsonAtomic(metadataPath, {{"recording", rf::recordingToJson(descriptor)}});
        rf::Session session;
        session.recording = descriptor;
        session.dsp.fftSize = 512;
        session.range = {0, 512};
        const auto sessionPath = directory.filePath("session.rfsession.json");
        rf::saveSession(sessionPath, session);
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.lastSession = sessionPath;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto *menu = window.findChild<QMenu *>("recentFilesMenu");
        QVERIFY(menu);
        rf::RecordingDescriptor reviewed;
        QTimer confirm, timeout;
        confirm.setInterval(10);
        timeout.setSingleShot(true);
        connect(&confirm, &QTimer::timeout, &window, [&] {
            if (auto *dialog = window.findChild<rf::ImportDialog *>()) {
                auto *buttons = dialog->findChild<QDialogButtonBox *>();
                if (buttons->button(QDialogButtonBox::Ok)->isEnabled()) {
                    reviewed = dialog->descriptor();
                    dialog->accept();
                }
            }
        });
        connect(&timeout, &QTimer::timeout, &window, [&] {
            if (auto *dialog = window.findChild<rf::ImportDialog *>())
                dialog->reject();
        });
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        confirm.start();
        timeout.start(5000);
        window.openPath(metadataPath);
        confirm.stop();
        timeout.stop();
        QCOMPARE(reviewed.path, descriptor.path);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(recentPaths(*menu), QStringList{metadataPath});
        auto *reopen = findAction(window, "Reopen last saved session");
        QVERIFY(reopen);
        reopen->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(recentPaths(*menu), (QStringList{sessionPath, metadataPath}));
        QCOMPARE(window.dspSettings().fftSize, 512);
        descriptor.centerFrequency = 2'000'000'000;
        rf::writeJsonAtomic(metadataPath, {{"recording", rf::recordingToJson(descriptor)}});
        confirm.start();
        timeout.start(5000);
        menu->actions()[1]->trigger();
        confirm.stop();
        timeout.stop();
        QCOMPARE(reviewed.centerFrequency.value_or(0), 2'000'000'000.0);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(recentPaths(*menu), (QStringList{metadataPath, sessionPath}));
        timeout.start(5000);
        menu->actions()[1]->trigger();
        timeout.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(recentPaths(*menu), (QStringList{sessionPath, metadataPath}));
        QVERIFY(!window.findChild<QCheckBox *>("absoluteFrequency")->isChecked());
        QCOMPARE(errors.count(), 0);
    }
    void textImportDialog()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("samples.csv"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray bytes("time,Q,I\n0,-0.25,0.5\n1,0.75,-0.125\n");
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        rf::ImportDialog dialog(file.fileName(), {});
        dialog.show();
        auto *input = dialog.findChild<QComboBox *>("inputFormat");
        auto *kind = dialog.findChild<QComboBox *>("sampleKind");
        auto *first = dialog.findChild<QSpinBox *>("firstColumn");
        auto *second = dialog.findChild<QSpinBox *>("secondColumn");
        auto *skip = dialog.findChild<QSpinBox *>("skipRows");
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        auto *preview = dialog.findChild<QPlainTextEdit *>();
        auto *rate = dialog.findChild<QLineEdit *>("sampleRate");
        auto *summary = dialog.findChild<QLabel *>("importSummary");
        QVERIFY(input && kind && first && second && skip && buttons && preview && rate && summary);
        QCOMPARE(input->currentIndex(), static_cast<int>(rf::InputFormat::Text));
        QVERIFY(first->isVisible());
        QVERIFY(!second->isVisible());
        kind->setCurrentIndex(1);
        first->setValue(3);
        second->setValue(2);
        skip->setValue(1);
        rate->setText("1000.25");
        auto *open = buttons->button(QDialogButtonBox::Ok);
        QTRY_VERIFY_WITH_TIMEOUT(open->isEnabled(), 5000);
        QVERIFY(preview->toPlainText().contains("I=0.5  Q=-0.25"));
        QCOMPARE(dialog.descriptor().import.firstColumn, 3);
        QCOMPARE(dialog.descriptor().sampleRate, 1000.25);
        second->setValue(3);
        QTRY_VERIFY_WITH_TIMEOUT(summary->text().contains("different columns"), 5000);
        QVERIFY(!open->isEnabled());
        second->setValue(2);
        QTRY_VERIFY_WITH_TIMEOUT(open->isEnabled(), 5000);
        auto *notice = dialog.findChild<QLabel *>("importConversion");
        QVERIFY(notice);
        QVERIFY2(notice->height() >= notice->heightForWidth(notice->width()),
                 "Import conversion notice is clipped");
        const auto image = qEnvironmentVariable("RF_IMPORT_SCREENSHOT");
        if (!image.isEmpty())
            QVERIFY(dialog.grab().save(image));
    }
    void audioImportDialog()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("samples.wav"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        // Standard stereo PCM16 WAV: 48 kHz, two frames, I/Q = 0.5/-0.25.
        const auto bytes = QByteArray::fromHex(
            "524946462c00000057415645666d7420100000000100020080bb000000ee020004001000"
            "6461746108000000004000e0004000e0");
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        rf::ImportDialog dialog(file.fileName(), {});
        dialog.show();
        auto *kind = dialog.findChild<QComboBox *>("sampleKind");
        auto *rate = dialog.findChild<QLineEdit *>("sampleRate");
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        auto *preview = dialog.findChild<QPlainTextEdit *>();
        QVERIFY(kind && rate && buttons && preview);
        QCOMPARE(kind->currentIndex(), 0); // Stereo is not implicitly an RF I/Q stream.
        QVERIFY(!rate->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Ok)->isEnabled(), 5000);
        QCOMPARE(dialog.descriptor().sampleRate, 48000.0);
        QVERIFY(preview->toPlainText().contains("I=0.5  Q=0"));
        kind->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(buttons->button(QDialogButtonBox::Ok)->isEnabled(), 5000);
        QVERIFY(preview->toPlainText().contains("I=0.5  Q=-0.25"));
        auto *notice = dialog.findChild<QLabel *>("importConversion");
        QVERIFY(notice);
        QVERIFY2(notice->height() >= notice->heightForWidth(notice->width()),
                 "Import conversion notice is clipped");
        const auto image = qEnvironmentVariable("RF_AUDIO_IMPORT_SCREENSHOT");
        if (!image.isEmpty())
            QVERIFY(dialog.grab().save(image));
    }
    void importControllerCancellation_data()
    {
        QTest::addColumn<bool>("open");
        QTest::newRow("inspect") << false;
        QTest::newRow("open") << true;
    }
    void importControllerCancellation()
    {
        QFETCH(bool, open);
        QTemporaryDir directory;
        QFile file(directory.filePath("large.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto bytes = QByteArray("0.5\n").repeated(4000000);
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        rf::RecordingDescriptor slow;
        slow.path = file.fileName();
        slow.import.input = rf::InputFormat::Text;
        slow.format.kind = rf::SampleKind::Real;
        rf::AnalysisController controller;
        WorkerSignals observed(controller);
        QSignalSpy opened(&observed, &WorkerSignals::recordingOpened);
        QSignalSpy finished(&observed, &WorkerSignals::finished);
        QSignalSpy failed(&observed, &WorkerSignals::failed);
        if (open)
            controller.open(slow, {});
        else
            controller.inspect(slow);
        QTest::qWait(30);
        const auto quick = toneRecording(directory.filePath("quick.iq"), {8});
        const auto generation = controller.inspect(quick);
        QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 5000);
        QCOMPARE(opened.front().front().toULongLong(), generation);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(finished.front()[1].toString().contains("Cancelled"));
        QCOMPARE(failed.count(), 0);
    }
    void partialImportDialog()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("downloading.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(QByteArray::fromHex("004000e0").repeated(256) + "x"), qint64{1025});
        file.close();
        rf::ImportDialog dialog(file.fileName(), {});
        dialog.show();
        auto *partial = dialog.findChild<QCheckBox *>("allowPartial");
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        auto *preview = dialog.findChild<QPlainTextEdit *>();
        auto *summary = dialog.findChild<QLabel *>("importSummary");
        QVERIFY(partial && buttons && preview && summary);
        auto *open = buttons->button(QDialogButtonBox::Ok);
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("Incomplete frame"), 5000);
        QVERIFY(!open->isEnabled());
        QVERIFY(!dialog.descriptor().allowPartial);
        partial->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(open->isEnabled(), 5000);
        QVERIFY(dialog.descriptor().allowPartial);
        QVERIFY(summary->text().contains("256 frames"));
        QVERIFY(summary->text().contains("1 trailing byte(s) ignored"));
        QVERIFY(preview->toPlainText().contains("I=0.5  Q=-0.25"));
        partial->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("Incomplete frame"), 5000);
        QVERIFY(!open->isEnabled());
        auto descriptor = dialog.descriptor();
        descriptor.allowPartial = true;
        dialog.setDescriptor(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(open->isEnabled(), 5000);
        const auto imagePath = qEnvironmentVariable("RF_PARTIAL_IMPORT_SCREENSHOT");
        if (!imagePath.isEmpty())
            QVERIFY(dialog.grab().save(imagePath));
    }
    void partialPreviewAfterAppend()
    {
        QTemporaryDir directory;
        auto descriptor = toneRecording(directory.filePath("downloading.iq"), {4, 4});
        descriptor.allowPartial = true;
        auto recording = std::make_shared<rf::Recording>(descriptor);
        rf::AnalysisController controller;
        WorkerSignals observed(controller);
        QSignalSpy previews(&observed, &WorkerSignals::previewReady);
        QSignalSpy averages(&observed, &WorkerSignals::averageReady);
        QSignalSpy failed(&observed, &WorkerSignals::failed);
        rf::DspSettings settings;
        settings.fftSize = 256;
        controller.preview(recording, {0, 512}, settings);
        QTRY_COMPARE_WITH_TIMEOUT(previews.count(), 1, 5000);
        QFile file(descriptor.path);
        QVERIFY(file.open(QIODevice::Append));
        QCOMPARE(file.write(QByteArray(1025, char{0})), qint64{1025});
        file.close();
        controller.preview(recording, {0, 512}, settings);
        QTRY_COMPARE_WITH_TIMEOUT(previews.count(), 2, 5000);
        QCOMPARE(recording->frameCount(), std::uint64_t{512});
        controller.average(recording, {0, 512}, settings);
        QTRY_COMPARE_WITH_TIMEOUT(averages.count(), 1, 5000);
        QCOMPARE(failed.count(), 0);
    }
    void partialReloadButton()
    {
        QTemporaryDir directory;
        const auto partialPath = directory.filePath("downloading.iq");
        auto partial = toneRecording(partialPath, {4, 4});
        partial.allowPartial = true;
        partial.annotations.push_back({600, 64, "Later burst"});
        const auto normalPath = directory.filePath("complete.iq");
        auto normal = toneRecording(normalPath, {4, 4});

        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        const auto sessionPath = directory.filePath("partial.rfsession.json");
        rf::Session session;
        session.recording = rf::Recording(partial).descriptor();
        QVERIFY(session.recording.allowPartial);
        QCOMPARE(session.recording.dataBytes.value_or(0), std::uint64_t{512 * 4});
        session.dsp.fftSize = 256;
        session.range = {0, 512};
        rf::saveSession(sessionPath, session);
        saved.lastSession = sessionPath;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);

        rf::MainWindow window(nullptr, preferences);
        window.show();
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        auto *reload = window.findChild<QPushButton *>("reloadPartialRecording");
        auto *averageSelection = window.findChild<QPushButton *>("averageSelection");
        auto *captureTrace = window.findChild<QPushButton *>("captureSpectrumTrace");
        auto *bankLegend = window.findChild<QListWidget *>("spectrumBankLegend");
        auto *bookmarksDock = window.findChild<QDockWidget *>("bookmarksDock");
        auto *controlsDock = window.findChild<QDockWidget *>("controlsDock");
        QVERIFY(reload && averageSelection && captureTrace && bankLegend && bookmarksDock &&
                controlsDock);
        auto *bookmarksList = bookmarksDock->findChild<QListWidget *>();
        QVERIFY(bookmarksList);

        // Hidden before any recording is open and for complete recordings.
        QVERIFY(!reload->isVisible());
        window.openRecording(normal);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QVERIFY(!reload->isVisible());

        // Opening a partial recording shows the button and clips future annotations.
        window.openRecording(partial);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QVERIFY(reload->isVisible());
        QCOMPARE(window.selectedRange(), (rf::FrameRange{0, 512}));
        QCOMPARE(bookmarksList->count(), 0);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(controlsDock->grab().save(screenshots + "/partial-controls-dock.png"));
        }

        // Capturing an average trace before reload, then appending complete frames plus a
        // trailing byte and reloading clears stale bank traces, loads the new frames, and
        // restores annotations that were previously beyond the snapshot end.
        averageSelection->click();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && captureTrace->isEnabled(), 10000);
        captureTrace->click();
        QCOMPARE(bankLegend->count(), 1);
        {
            QFile file(partialPath);
            QVERIFY(file.open(QIODevice::Append));
            QCOMPARE(file.write(QByteArray::fromHex("00400000").repeated(256) + "x"),
                     qint64{256 * 4 + 1});
        }
        reload->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            !window.isBusy() && window.previewResult() && window.selectedRange().end == 768, 10000);
        QCOMPARE(window.selectedRange(), (rf::FrameRange{0, 768}));
        QVERIFY(reload->isVisible());
        QCOMPARE(bankLegend->count(), 0);
        QVERIFY(!captureTrace->isEnabled());
        QCOMPARE(bookmarksList->count(), 1);
        QVERIFY(bookmarksList->item(0)->text().contains("Later burst"));
        averageSelection->click();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && captureTrace->isEnabled(), 10000);
        captureTrace->click();
        QCOMPARE(bankLegend->count(), 1);
        QCOMPARE(errors.count(), 0);

        // Explicit dataBytes caps on partial imports stay honored across reloads.
        auto capped = partial;
        capped.dataBytes = 900 * 4;
        window.openRecording(capped);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(window.selectedRange(), (rf::FrameRange{0, 768}));
        {
            QFile file(partialPath);
            QVERIFY(file.open(QIODevice::Append));
            QCOMPARE(file.write(QByteArray::fromHex("00400000").repeated(256)), qint64{256 * 4});
        }
        reload->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            !window.isBusy() && window.previewResult() && window.selectedRange().end == 900, 10000);
        QCOMPARE(window.selectedRange(), (rf::FrameRange{0, 900}));

        // Reopening a saved partial session keeps its snapshot bounds until reloaded.
        auto *reopenSession = findAction(window, "Reopen last saved session");
        QVERIFY(reopenSession);
        reopenSession->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            !window.isBusy() && window.previewResult() && window.selectedRange().end == 512, 10000);
        QVERIFY(reload->isVisible());
        reload->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            !window.isBusy() && window.previewResult() && window.selectedRange().end == 1024,
            10000);
        QCOMPARE(window.selectedRange(), (rf::FrameRange{0, 1024}));

        // A failed reload keeps the button available so the user can retry once readable.
        QVERIFY(QFile::resize(partialPath, 0));
        reload->click();
        QTRY_COMPARE_WITH_TIMEOUT(errors.count(), 1, 10000);
        QVERIFY(!window.isBusy());
        QVERIFY(reload->isVisible());
        toneRecording(partialPath, {4, 4});
        reload->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            !window.isBusy() && window.previewResult() && window.selectedRange().end == 512, 10000);
        QVERIFY(reload->isVisible());

        // Switching back to a complete recording hides the button again.
        window.openRecording(normal);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QVERIFY(!reload->isVisible());
        auto invalidPartial = normal;
        invalidPartial.import.input = rf::InputFormat::Text;
        invalidPartial.allowPartial = true;
        window.openRecording(invalidPartial);
        QCOMPARE(errors.count(), 2);
        QVERIFY(!reload->isVisible());
        if (!screenshots.isEmpty())
            QVERIFY(controlsDock->grab().save(screenshots + "/normal-controls-dock.png"));
    }
    void baudlinePalette()
    {
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {0, 20};
        result->frequencies = {0, 1, 2, 3, 4, 5, 6};
        result->columns = 7;
        result->rowStarts = {0, 10};
        result->waterfall = {0, 1e-20, 1e-10, 1e-5, 1, 10, qQNaN(),
                             0, 1e-20, 1e-10, 1e-5, 1, 10, qQNaN()};
        plot.setPreview(result, 10);
        rf::ViewSettings view;
        view.palette = "Baudline";
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.show();
        moveMouse(&plot, QPoint(10, 10));
        const auto rendered = plot.grab().toImage();
        const auto pixel = [&](int x, int y) {
            return rendered.pixelColor(qRound(x * rendered.devicePixelRatio()),
                                       qRound(y * rendered.devicePixelRatio()));
        };
        const std::array<QColor, 7> expected{QColor("#000000"), QColor("#000000"),
                                             QColor("#000000"), QColor(0, 125, 86),
                                             QColor("#00F9AB"), QColor("#00F9AB"),
                                             QColor(160, 30, 130)};
        for (int column = 0; column < 7; ++column)
            QCOMPARE(pixel(76 + qRound((column + 0.5) * 500 / 7), 212), expected[column]);
        QCOMPARE(pixel(587, 32), QColor("#00F9AB"));
        QCOMPARE(pixel(587, 152), QColor(0, 125, 86));
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(plot.grab().save(screenshots + "/baudline-palette.png"));
        }
    }
    void waterfallColorRangeOnZoom_data()
    {
        QTest::addColumn<bool>("adaptive");
        QTest::newRow("adaptive") << true;
        QTest::newRow("fixed") << false;
    }
    void waterfallColorRangeOnZoom()
    {
        QFETCH(bool, adaptive);
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        auto full = std::make_shared<rf::PreviewResult>();
        full->range = {0, 200};
        full->frequencies = {0, 1, 2};
        full->columns = 3;
        full->rowStarts = {0, 100};
        full->waterfall = {1, 1e-6, 1e-6, 1e-6, 1e-6, 1e-6};
        plot.setPreview(full, 100);
        rf::ViewSettings view;
        view.autoRange = true;
        view.waterfallAutoRangeOnZoom = adaptive;
        view.palette = "Grayscale";
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.show();
        moveMouse(&plot, QPoint(10, 10));
        const auto pixel = [&plot] {
            const auto image = plot.grab().toImage();
            return image.pixelColor(qRound(490 * image.devicePixelRatio()),
                                    qRound(92 * image.devicePixelRatio()));
        };
        const auto originalNoise = pixel();
        QCOMPARE(originalNoise, QColor(61, 61, 61));
        // Both time and frequency zoom exclude the strong signal.
        plot.setRecordingExtent({0, 200}, 1);
        plot.setViewport({100, 200});
        plot.setFrequencyRange(1, 3);
        auto noise = std::make_shared<rf::PreviewResult>(*full);
        noise->range = {100, 200};
        noise->waterfallBand = std::pair{1.0, 3.0};
        noise->columns = 2;
        noise->rowStarts = {100, 150};
        noise->waterfall.assign(4, 1e-6);
        plot.setDetail(noise);
        QCOMPARE(pixel(), adaptive ? QColor(246, 246, 246) : originalNoise);
        // Switching the option applies immediately and can freeze the zoomed limits.
        view.waterfallAutoRangeOnZoom = true;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        QCOMPARE(pixel(), QColor(246, 246, 246));
        view.waterfallAutoRangeOnZoom = false;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        auto pending = std::make_shared<rf::PreviewResult>(*noise);
        pending->complete = false;
        pending->waterfall.assign(4, qQNaN());
        plot.setDetail(pending);
        QCOMPARE(pixel(), QColor(30, 43, 58));
        plot.setDetail(noise);
        QCOMPARE(pixel(), QColor(246, 246, 246));
        auto quieter = std::make_shared<rf::PreviewResult>(*noise);
        quieter->waterfall.assign(4, 1e-8);
        plot.setDetail(quieter);
        QCOMPARE(pixel(), QColor(184, 184, 184));
        // An exact overview and a palette change retain the same limits.
        plot.setPreview(quieter, 100, false);
        view.palette = "Baudline";
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        QCOMPARE(pixel(), QColor(0, 180, 124));
        view.palette = "Grayscale";
        view.autoRange = false;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        QCOMPARE(pixel(), QColor(51, 51, 51));
        view.autoRange = true;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        QCOMPARE(pixel(), QColor(246, 246, 246));
        // Loading a new analysis context establishes a new fixed range.
        plot.clear();
        plot.setPreview(full, 100);
        QCOMPARE(pixel(), originalNoise);
    }
    void spectrumCrosshair()
    {
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->frequencies = {0, 1000, 2000};
        result->spectrum.power = {0.25, 0.5, 0.25};
        plot.setPreview(result);
        rf::ViewSettings view;
        view.autoRange = false;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.show();
        moveMouse(&plot, QPoint(10, 10));
        const auto original = plot.grab().toImage();
        QSignalSpy cursor(&plot, &rf::SpectrumPlot::cursorChanged);
        moveMouse(&plot, QPoint(276, 152));
        QVERIFY(!cursor.isEmpty());
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 800 Hz · -50.0 dBFS"));
        const auto crosshair = plot.grab().toImage();
        const auto pixel = [](const QImage &image, int x, int y) {
            return image.pixelColor(qRound(x * image.devicePixelRatio()),
                                    qRound(y * image.devicePixelRatio()));
        };
        int vertical = 0, horizontal = 0;
        for (int y = 32; y < 272; ++y)
            vertical += pixel(crosshair, 276, y) != pixel(original, 276, y);
        for (int x = 76; x < 576; ++x)
            horizontal += pixel(crosshair, x, 152) != pixel(original, x, 152);
        QVERIFY(vertical > 100);
        QVERIFY(horizontal > 250);
        QCOMPARE(pixel(crosshair, 475, 215), pixel(original, 475, 215));
        view.autoRange = true;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        moveMouse(&plot, QPoint(276, 152));
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 800 Hz · -41.5 dBFS"));
        // Crosshair follows axis coordinates, independently of the FFT bin center.
        plot.setFrequencyRange(500, 1500);
        view.autoRange = false;
        view.absoluteFrequency = true;
        view.colorMin = -120;
        view.colorMax = -20;
        plot.setView(view, rf::PowerScale::Density, 1'000'000'000);
        moveMouse(&plot, QPoint(276, 152));
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 1000000900 Hz · -70.0 dBFS/Hz"));
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(plot.grab().save(screenshots + "/spectrum-crosshair.png"));
            plot.resize(360, 180);
            moveMouse(&plot, QPoint(315, 135));
            QVERIFY(plot.grab().save(screenshots + "/spectrum-crosshair-small.png"));
            plot.resize(600, 310);
        }
        view = {};
        view.autoRange = false;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.resetFrequency();
        moveMouse(&plot, QPoint(10, 10));
        QCOMPARE(plot.grab().toImage(), original);
        moveMouse(&plot, QPoint(276, 152));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&plot, &leave);
        QCOMPARE(plot.grab().toImage(), original);
        auto invalid = std::make_shared<rf::PreviewResult>(*result);
        invalid->spectrum.power.clear();
        invalid->spectrum.valid = false;
        plot.setPreview(invalid);
        cursor.clear();
        moveMouse(&plot, QPoint(276, 152));
        QCOMPARE(cursor.count(), 0);
        plot.clear();
        const auto empty = plot.grab().toImage();
        moveMouse(&plot, QPoint(276, 152));
        QCOMPARE(plot.grab().toImage(), empty);
    }
    void spectrumCrosshairOnWaterfall()
    {
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto descriptor = toneRecording(directory.filePath("signal.iq"), {4, 8, 12});
        descriptor.centerFrequency = 1'000'000'000;
        window.openRecording(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *spectrum = window.findChild<rf::SpectrumPlot *>("spectrumPlot");
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        QVERIFY(spectrum && waterfall);
        QCOMPARE(spectrum->width(), waterfall->width());
        moveMouse(waterfall, QPoint(10, 10));
        moveMouse(spectrum, QPoint(10, 10));
        const auto preview = window.previewResult();
        const auto original = waterfall->grab().toImage();
        const auto cursorPixels = [waterfall](const QImage &image, int x) {
            int count = 0;
            for (int y = 33; y < waterfall->height() - 38; ++y)
                count += image.pixelColor(qRound(x * image.devicePixelRatio()),
                                          qRound(y * image.devicePixelRatio())) ==
                         QColor("#8ecae6");
            return count;
        };
        const int x = 76 + (spectrum->width() - 100) / 3;
        moveMouse(spectrum, QPoint(x, 60));
        QVERIFY(cursorPixels(waterfall->grab().toImage(), x) > (waterfall->height() - 70) / 2);
        const QPointF zoomPosition(x, 60);
        QWheelEvent zoom(zoomPosition, spectrum->mapToGlobal(zoomPosition.toPoint()), {},
                         QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(spectrum, &zoom);
        moveMouse(spectrum, QPoint(x + 40, 60));
        auto *reset = findAction(window, "Reset frequency zoom");
        QVERIFY(reset);
        reset->trigger();
        const auto moved = waterfall->grab().toImage();
        QCOMPARE(cursorPixels(moved, x), 0);
        QVERIFY(cursorPixels(moved, x + 40) > (waterfall->height() - 70) / 2);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/spectrum-waterfall-crosshair.png"));
        }
        const auto size = window.size();
        window.resize(size.width() - 120, size.height());
        QCoreApplication::processEvents();
        QCOMPARE(spectrum->width(), waterfall->width());
        QVERIFY(cursorPixels(waterfall->grab().toImage(), x + 40) >
                (waterfall->height() - 70) / 2);
        window.resize(size);
        QCoreApplication::processEvents();
        moveMouse(spectrum, QPoint(10, 10));
        QCOMPARE(waterfall->grab().toImage(), original);
        moveMouse(spectrum, QPoint(x, 60));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(spectrum, &leave);
        QCOMPARE(waterfall->grab().toImage(), original);
        moveMouse(spectrum, QPoint(x, 60));
        auto invalid = std::make_shared<rf::PreviewResult>(*window.spectrumResult());
        invalid->spectrum.power.clear();
        invalid->spectrum.valid = false;
        spectrum->setPreview(invalid, false);
        QCOMPARE(waterfall->grab().toImage(), original);
        spectrum->setPreview(preview, false);
        moveMouse(spectrum, QPoint(x, 60));
        spectrum->clear();
        QCOMPARE(waterfall->grab().toImage(), original);
        QCOMPARE(window.previewResult(), preview);
        QVERIFY(!window.isBusy());
    }
    void averageDockLayout_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<bool>("restoreWorkspace");
        QTest::newRow("default") << QSize(1440, 980) << false;
        QTest::newRow("compact") << QSize(1200, 800) << false;
        QTest::newRow("large") << QSize(1920, 1080) << false;
        QTest::newRow("restored") << QSize(1440, 980) << true;
    }
    void averageDockLayout()
    {
        QFETCH(QSize, size);
        QFETCH(bool, restoreWorkspace);
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        if (restoreWorkspace) {
            rf::MainWindow previous(nullptr, preferences);
            previous.show();
            previous.findChild<QDockWidget *>("averageDock")->show();
            QCoreApplication::processEvents();
            saved.workspace = previous.saveState(1);
        }
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.resize(size);
        window.show();
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {8, 32, 64}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *averageAction = findAction(window, "Average entire recording");
        QVERIFY(averageAction);
        averageAction->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy(), 10000);
        auto *averageDock = window.findChild<QDockWidget *>("averageDock");
        auto *waveformDock = window.findChild<QDockWidget *>("waveformDock");
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        QVERIFY(averageDock && waveformDock && waterfall);
        QVERIFY(averageDock->isVisible());
        auto *plot = averageDock->findChild<rf::SpectrumPlot *>();
        auto *label = averageDock->findChild<QLabel *>();
        auto *maxHold = averageDock->findChild<QCheckBox *>();
        QVERIFY(plot && label && maxHold);
        QTRY_COMPARE(label->height(), label->heightForWidth(label->width()));
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/average-dock-" +
                                      QTest::currentDataTag() + ".png"));
        }
        QCOMPARE(maxHold->height(), maxHold->sizeHint().height());
        const auto bottom = [&window](QWidget *widget) {
            return widget->mapTo(&window, QPoint(0, widget->height())).y();
        };
        QCOMPARE(bottom(plot), bottom(waterfall));
        QCOMPARE(bottom(averageDock), bottom(waterfall));
        waveformDock->hide();
        QCoreApplication::processEvents();
        QCOMPARE(bottom(plot), bottom(waterfall));
        waveformDock->show();
        QCoreApplication::processEvents();
        QCOMPARE(bottom(plot), bottom(waterfall));
        window.resize(size + QSize(120, 80));
        QCoreApplication::processEvents();
        QCOMPARE(label->height(), label->heightForWidth(label->width()));
        QCOMPARE(bottom(plot), bottom(waterfall));
    }
    void ubuntuWaylandStartup_data()
    {
        QTest::addColumn<QByteArray>("platform");
        QTest::addColumn<QStringList>("arguments");
        QTest::addColumn<QByteArray>("plugin");
        QTest::newRow("default") << QByteArray() << QStringList() << QByteArray("libqxcb.so");
        QTest::newRow("environment-override") << QByteArray("offscreen") << QStringList()
                                              << QByteArray("libqoffscreen.so");
        QTest::newRow("command-line-override") << QByteArray()
                                               << QStringList{"-platform", "offscreen"}
                                               << QByteArray("libqoffscreen.so");
    }
    void ubuntuWaylandStartup()
    {
        if (QSysInfo::productType() != "ubuntu" || QSysInfo::productVersion() != "24.04" ||
            qEnvironmentVariableIsEmpty("DISPLAY") || qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
            QSKIP("Requires Ubuntu 24.04 with a live Wayland and XWayland display");
        QFETCH(QByteArray, platform);
        QFETCH(QStringList, arguments);
        QFETCH(QByteArray, plugin);
        QTemporaryDir directory;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.remove("QT_QPA_PLATFORM");
        if (!platform.isEmpty())
            environment.insert("QT_QPA_PLATFORM", QString::fromLatin1(platform));
        environment.insert("QT_DEBUG_PLUGINS", "1");
        environment.insert("XDG_SESSION_TYPE", "wayland");
        environment.insert("XDG_CONFIG_HOME", directory.path());
        QProcess process;
        process.setProcessEnvironment(environment);
        arguments.append("--smoke-test");
        process.start(QCoreApplication::applicationDirPath() + "/croccospectrum", arguments);
        QVERIFY(process.waitForFinished(10000));
        const auto errors = process.readAllStandardError();
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QVERIFY2(process.exitCode() == 0, errors.constData());
        QVERIFY2(errors.contains(plugin + "\" loaded library"), errors.constData());
    }
    void dockDragPlacement_data()
    {
        QTest::addColumn<QString>("dockName");
        QTest::newRow("controls") << QString("controlsDock");
        QTest::newRow("average") << QString("averageDock");
        QTest::newRow("waveform") << QString("waveformDock");
        QTest::newRow("bookmarks") << QString("bookmarksDock");
    }
    void dockDragPlacement()
    {
        if (QGuiApplication::platformName() != "xcb")
            QSKIP("Requires X11/XWayland to verify desktop placement during dock dragging");
        QFETCH(QString, dockName);
        QTemporaryDir directory;
        rf::MainWindow window(nullptr, directory.filePath("preferences.json"));
        window.resize(1000, 700);
        window.move(100, 100);
        window.show();
        auto *panel = window.findChild<QDockWidget *>(dockName);
        QVERIFY(panel);
        panel->show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::qWait(100);
        const QPoint press(100, 10);
        const QPoint outside = window.mapToGlobal(QPoint(window.width() + 200, 100));
        QTest::mousePress(panel, Qt::LeftButton, Qt::NoModifier, press);
        moveMouse(panel, panel->mapFromGlobal(outside), Qt::LeftButton);
        QTest::mouseRelease(panel, Qt::LeftButton, Qt::NoModifier, panel->mapFromGlobal(outside));
        QTRY_VERIFY(panel->isFloating());
        QTRY_VERIFY((panel->mapToGlobal(press) - outside).manhattanLength() < 40);
        QVERIFY(!window.frameGeometry().contains(panel->frameGeometry().center()));
        QCOMPARE(QWidget::mouseGrabber(), nullptr);

        const QPoint target = window.mapToGlobal(QPoint(20, window.height() / 2));
        QTest::mousePress(panel, Qt::LeftButton, Qt::NoModifier, press);
        moveMouse(panel, panel->mapFromGlobal(target), Qt::LeftButton);
        QTest::qWait(300);
        QTest::mouseRelease(panel, Qt::LeftButton, Qt::NoModifier, panel->mapFromGlobal(target));
        QTRY_VERIFY(!panel->isFloating());
        QCOMPARE(window.dockWidgetArea(panel), Qt::LeftDockWidgetArea);
        QVERIFY(panel->isVisible());
    }
    void maximizedFloatingDock_data()
    {
        QTest::addColumn<QString>("dockName");
        QTest::newRow("average") << QString("averageDock");
        QTest::newRow("waveform") << QString("waveformDock");
    }
    void maximizedFloatingDock()
    {
        QFETCH(QString, dockName);
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {8, 32, 64}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *averageAction = findAction(window, "Average entire recording");
        QVERIFY(averageAction);
        averageAction->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy(), 10000);
        auto *panel = window.findChild<QDockWidget *>(dockName);
        QVERIFY(panel);
        panel->setFloating(true);
        panel->show();
        int ticks = 0;
        QTimer heartbeat;
        connect(&heartbeat, &QTimer::timeout, this, [&ticks] { ++ticks; });
        heartbeat.start(20);
        for (auto *screen : QGuiApplication::screens()) {
            panel->showNormal();
            panel->setScreen(screen);
            panel->move(screen->availableGeometry().topLeft() + QPoint(40, 40));
            QTest::qWait(100);
            QTest::mousePress(panel, Qt::LeftButton, Qt::NoModifier, QPoint(100, 10));
            QTimer::singleShot(50, &window, [] { QDrag::cancel(); });
            moveMouse(panel, QPoint(150, 10), Qt::LeftButton);
            panel->showMaximized();
            QTest::mouseRelease(panel, Qt::LeftButton, Qt::NoModifier, QPoint(150, 10));
            QTest::qWait(300);
            QTRY_VERIFY_WITH_TIMEOUT(panel->isMaximized(), 2000);
            const int before = ticks;
            QTRY_VERIFY_WITH_TIMEOUT(ticks >= before + 3, 2000);
            auto *absolute = window.findChild<QCheckBox *>("absoluteFrequency");
            QVERIFY(absolute);
            const bool checked = absolute->isChecked();
            QTest::mouseClick(window.windowHandle(), Qt::LeftButton, Qt::NoModifier,
                              absolute->mapTo(&window, QPoint(8, absolute->height() / 2)));
            QCOMPARE(absolute->isChecked(), !checked);
            QCOMPARE(QWidget::mouseGrabber(), nullptr);
        }
        panel->showNormal();
        panel->setFloating(false);
        QVERIFY(!panel->isFloating());
    }
    void spectrumCrosshairDuringMeasurements()
    {
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->frequencies = {0, 1000, 2000};
        result->spectrum.power = {0.25, 0.5, 0.25};
        plot.setPreview(result);
        rf::ViewSettings view;
        view.autoRange = false;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.show();
        QSignalSpy cursor(&plot, &rf::SpectrumPlot::cursorChanged);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(76, 200));
        moveMouse(&plot, QPoint(326, 200));
        QVERIFY(!cursor.isEmpty());
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 1000 Hz · -70.0 dBFS"));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(326, 200));
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(201, 200));
        moveMouse(&plot, QPoint(451, 200), Qt::LeftButton, Qt::ShiftModifier);
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 1500 Hz · -70.0 dBFS"));
        QVERIFY(plot.measurementText().contains("Start: 1 kHz · End: 2 kHz"));
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(451, 200));
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(plot.grab().save(screenshots + "/spectrum-crosshair-selection.png"));
        }
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(576, 200));
        moveMouse(&plot, QPoint(326, 200), Qt::LeftButton, Qt::ShiftModifier);
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 1000 Hz · -70.0 dBFS"));
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(326, 200));
        QVERIFY(plot.measurementText().contains("Δf: 0 Hz"));
    }
    void spectrumMeasurement_data()
    {
        QTest::addColumn<bool>("shiftEnd");
        QTest::newRow("plain-end") << false;
        QTest::newRow("shift-end") << true;
    }
    void spectrumMeasurement()
    {
        QFETCH(bool, shiftEnd);
        const auto endModifiers = shiftEnd ? Qt::ShiftModifier : Qt::NoModifier;
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->frequencies = {-2000, -1000, 0, 1000, 2000};
        result->spectrum.power = {0, 0.25, 1, 0.25, 0};
        result->spectrumStart = 256;
        result->spectrum.enbwHz = result->frequencies[1] - result->frequencies[0];
        plot.setPreview(result);
        plot.show();
        QSignalSpy ranges(&plot, &rf::SpectrumPlot::frequencyRangeChanged);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(176, 180));
        QVERIFY(plot.isMeasuring());
        moveMouse(&plot, QPoint(276, 180));
        QVERIFY(plot.measurementText().contains("Δf: 1 kHz"));
        QTest::mouseClick(&plot, Qt::LeftButton, endModifiers, QPoint(276, 180));
        QVERIFY(!plot.isMeasuring());
        // Sum(0.25, 1) = 1.25 with rectangular ENBW equal to bin spacing.
        QVERIFY(plot.measurementText().contains("1.0 dBFS"));
        QVERIFY(plot.measurementText().contains("frame 256"));
        QCOMPARE(ranges.count(), 0);
        const auto text = plot.measurementText();
        plot.resize(420, 230);
        plot.setFrequencyRange(-1500, 1500);
        rf::ViewSettings view;
        view.palette = "Inferno";
        view.colorMin = -120;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        QCOMPARE(plot.measurementText(), text);
        plot.resize(600, 310);
        plot.resetFrequency();
        auto next = std::make_shared<rf::PreviewResult>(*result);
        next->spectrumStart = 512;
        next->spectrum.power = {0, 0.5, 0.5, 0.25, 0};
        plot.setPreview(next, false);
        QVERIFY(plot.measurementText().contains("0.0 dBFS"));
        QVERIFY(plot.measurementText().contains("frame 512"));
        view.absoluteFrequency = true;
        plot.setView(view, rf::PowerScale::Spectrum, 1'000'000'000);
        QVERIFY(plot.measurementText().contains("Δf: 1 kHz"));
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(plot.grab().save(screenshots + "/spectrum-measurement.png"));
            plot.resize(360, 180);
            QVERIFY(plot.grab().save(screenshots + "/spectrum-measurement-small.png"));
        }
        QTest::keyClick(&plot, Qt::Key_Escape);
        QVERIFY(plot.measurementText().isEmpty());
        plot.resize(600, 310);
        plot.setView({}, rf::PowerScale::Spectrum, 0);
        // Reverse direction, then replace with a same-bin zero-power selection.
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(276, 180));
        QTest::mouseClick(&plot, Qt::LeftButton, endModifiers, QPoint(176, 180));
        QVERIFY(!plot.isMeasuring());
        QVERIFY(plot.measurementText().contains("Δf: 1 kHz"));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(76, 180));
        QVERIFY(plot.isMeasuring());
        QTest::mouseDClick(&plot, Qt::LeftButton, endModifiers, QPoint(76, 180));
        QVERIFY(!plot.isMeasuring());
        QVERIFY(plot.measurementText().contains("Δf: 0 Hz"));
        QVERIFY(plot.measurementText().contains("−∞ dBFS"));
        result->spectrum.enbwHz = result->frequencies[1] - result->frequencies[0];
        plot.setPreview(result);
        QVERIFY(plot.measurementText().isEmpty());
    }
    void spectrumMeasurementEditing_data()
    {
        QTest::addColumn<bool>("reversed");
        QTest::newRow("forward") << false;
        QTest::newRow("reverse") << true;
    }
    void spectrumMeasurementEditing()
    {
        QFETCH(bool, reversed);
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->frequencies = {0, 1000, 2000, 3000, 4000, 5000, 6000};
        result->spectrum.power = {1, 1, 1, 1, 4, 4, 4};
        result->spectrum.enbwHz = result->frequencies[1] - result->frequencies[0];
        plot.setPreview(result);
        plot.show();
        const QPoint first(159, 200), last(326, 200);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, reversed ? last : first);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, reversed ? first : last);
        QVERIFY(plot.measurementText().contains("4.8 dBFS"));
        QSignalSpy ranges(&plot, &rf::SpectrumPlot::frequencyRangeChanged);
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(243, 200));
        QVERIFY(plot.isMeasuring());
        moveMouse(&plot, QPoint(326, 200), Qt::LeftButton, Qt::ShiftModifier);
        // Move one bin: sum(1, 1, 4) = 6, while width stays 2 kHz.
        QVERIFY(plot.measurementText().contains("7.8 dBFS"));
        QVERIFY(plot.measurementText().contains("Δf: 2 kHz"));
        QVERIFY(plot.measurementText().contains(reversed ? "Start: 4 kHz · End: 2 kHz"
                                                        : "Start: 2 kHz · End: 4 kHz"));
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(326, 200));
        QVERIFY(!plot.isMeasuring());
        shiftDrag(&plot, QPoint(243, 200), QPoint(159, 200));
        QVERIFY(plot.measurementText().contains("Δf: 3 kHz"));
        shiftDrag(&plot, QPoint(409, 200), QPoint(493, 200));
        QVERIFY(plot.measurementText().contains("Δf: 4 kHz"));
        // Cross the other marker, then move the band beyond both plot edges.
        shiftDrag(&plot, QPoint(159, 200), QPoint(576, 200));
        QVERIFY(plot.measurementText().contains("Δf: 1 kHz"));
        QVERIFY(plot.measurementText().contains("9.0 dBFS"));
        shiftDrag(&plot, QPoint(534, 200), QPoint(-100, 200));
        QVERIFY(plot.measurementText().contains("Δf: 1 kHz"));
        QVERIFY(plot.measurementText().contains("3.0 dBFS"));
        shiftDrag(&plot, QPoint(118, 200), QPoint(800, 200));
        QVERIFY(plot.measurementText().contains("Δf: 1 kHz"));
        QVERIFY(plot.measurementText().contains("9.0 dBFS"));
        QCOMPARE(ranges.count(), 0);
        // A click without a drag still begins a replacement measurement.
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(534, 200));
        QVERIFY(plot.isMeasuring());
        QTest::keyClick(&plot, Qt::Key_Escape);
        QVERIFY(!plot.isMeasuring());
        QVERIFY(plot.measurementText().isEmpty());
    }
    void spectrumMeasurementDensityAndInvalid()
    {
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        // Real-input axis includes Nyquist. Select all bins, including zero.
        result->frequencies = {0, 1000, 2000};
        result->spectrum.power = {0, 1, 2};
        result->spectrum.enbwHz = result->frequencies[1] - result->frequencies[0];
        plot.setPreview(result);
        plot.setView({}, rf::PowerScale::Density, 0);
        plot.show();
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(76, 180));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(576, 180));
        QVERIFY(plot.measurementText().contains("Δf: 2 kHz"));
        QVERIFY(plot.measurementText().contains("34.8 dBFS"));
        auto invalid = std::make_shared<rf::PreviewResult>(*result);
        invalid->spectrum.valid = false;
        invalid->spectrum.power.clear();
        plot.setPreview(invalid, false);
        QVERIFY(plot.measurementText().contains("unavailable"));
        QVERIFY(plot.measurementText().contains("Δf: 2 kHz"));
        QVERIFY(!plot.grab().isNull());
        plot.clear();
        QVERIFY(plot.measurementText().isEmpty());
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(76, 180));
        QVERIFY(!plot.isMeasuring());
        auto average = std::make_shared<rf::AverageResult>();
        average->frequencies = result->frequencies;
        average->averagePower = {0, 1, 2};
        average->maxPower = {0, 4, 8};
        average->validWindows = 1;
        plot.setAverage(average, false);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(76, 180));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(576, 180));
        QVERIFY(plot.measurementText().contains("Average trace"));
        plot.setAverage(average, true);
        QVERIFY(plot.measurementText().contains("40.8 dBFS"));
        QVERIFY(plot.measurementText().contains("Max-hold trace"));
    }
    void occupiedBandwidth_data()
    {
        QTest::addColumn<int>("trace");
        QTest::addColumn<bool>("density");
        QTest::addColumn<bool>("reversed");
        for (int trace = 0; trace < 3; ++trace)
            for (bool density : {false, true})
                for (bool reversed : {false, true})
                    QTest::newRow(qPrintable(QString("%1-%2-%3")
                        .arg(trace).arg(density).arg(reversed)))
                        << trace << density << reversed;
    }
    void occupiedBandwidth()
    {
        QFETCH(int, trace);
        QFETCH(bool, density);
        QFETCH(bool, reversed);
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        const auto scale = density ? rf::PowerScale::Density : rf::PowerScale::Spectrum;
        plot.setView({}, scale, 0);
        auto result = std::make_shared<rf::PreviewResult>();
        result->frequencies = {0, 1000, 2000, 3000, 4000, 5000, 6000};
        result->spectrum.power = {1000, 1000, 1, 2, 1, 1000, 1000};
        result->spectrum.enbwHz = 1500;
        for (auto &power : result->spectrum.power)
            power *= density ? 0.001 : 1.5;
        auto average = std::make_shared<rf::AverageResult>();
        average->frequencies = result->frequencies;
        average->averagePower = result->spectrum.power;
        average->maxPower = result->spectrum.power;
        average->maxPower[3] *= 4;
        average->enbwHz = 1500;
        average->validWindows = 2;
        if (trace == 0)
            plot.setPreview(result);
        else
            plot.setAverage(average, trace == 2);
        plot.show();
        const QPoint first(243, 200), last(409, 200);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, reversed ? last : first);
        QVERIFY(!plot.measurementText().contains("99% OBW"));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, reversed ? first : last);
        const auto occupied = plot.bandMeasurements()["selected"].toObject()
                                  ["occupied_bandwidth"].toObject();
        QVERIFY(occupied["available"].toBool());
        const double lower = trace == 2 ? 1550 : 1520;
        const double upper = trace == 2 ? 4450 : 4480;
        QCOMPARE(occupied["lower_hz"].toDouble(), lower);
        QCOMPARE(occupied["upper_hz"].toDouble(), upper);
        QCOMPARE(occupied["bandwidth_hz"].toDouble(), upper - lower);
        QVERIFY(plot.measurementText().contains(trace == 2 ? "99% OBW: 2.9 kHz"
                                                          : "99% OBW: 2.96 kHz"));
        QVERIFY(plot.measurementText().contains("OBW lower: " + rf::frequencyText(lower)));
        rf::ViewSettings view;
        view.absoluteFrequency = true;
        plot.setView(view, scale, 1e9);
        QVERIFY(plot.measurementText().contains("OBW lower: " + rf::frequencyText(1e9 + lower)));
        QCOMPARE(plot.bandMeasurements()["selected"].toObject()["occupied_bandwidth"].toObject(),
                 occupied);
        plot.resize(360, 180);
        QCoreApplication::processEvents();
        const QRect body(0, 0, plot.width() - 120, 10000);
        const int textHeight = plot.fontMetrics().boundingRect(
            body, Qt::TextWordWrap, plot.measurementText()).height();
        QVERIFY(textHeight <= plot.height() - 86);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty() && trace == 0 && !density && !reversed) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(plot.grab().save(screenshots + "/occupied-bandwidth-small.png"));
            plot.resize(700, 360);
            QVERIFY(plot.grab().save(screenshots + "/occupied-bandwidth.png"));
        }
        if (trace == 0) {
            auto silent = std::make_shared<rf::PreviewResult>(*result);
            std::fill(silent->spectrum.power.begin(), silent->spectrum.power.end(), 0);
            plot.setPreview(silent, false);
            QVERIFY(plot.measurementText().contains("99% OBW: unavailable"));
            QVERIFY(!plot.bandMeasurements()["selected"].toObject()["occupied_bandwidth"]
                         .toObject()["available"].toBool());
        }
        QTest::keyClick(&plot, Qt::Key_Escape);
        QVERIFY(plot.bandMeasurements().isEmpty());
    }
    void spectrumMeasurementUsesEveryBin()
    {
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        constexpr std::size_t bins = 1'048'576;
        result->frequencies.resize(bins);
        result->spectrum.power.resize(bins);
        for (std::size_t bin = 0; bin < bins; ++bin)
            result->frequencies[bin] = static_cast<double>(bin) - 524288;
        result->spectrum.power[500000] = 1;
        result->spectrum.enbwHz = result->frequencies[1] - result->frequencies[0];
        plot.setPreview(result);
        plot.show();
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(76, 180));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(576, 180));
        // Integrate all numerical bins, including a tone between screen sample points.
        QVERIFY(plot.measurementText().contains("0.0 dBFS"));
        QVERIFY(plot.measurementText().contains("Δf: 1.048575 MHz"));
        const auto occupied = plot.bandMeasurements()["selected"].toObject()
                                  ["occupied_bandwidth"].toObject();
        QVERIFY(occupied["available"].toBool());
        QVERIFY(std::abs(occupied["bandwidth_hz"].toDouble() - 0.99) < 1e-10);
    }
    void spectralPeaks_data()
    {
        QTest::addColumn<int>("trace");
        QTest::addColumn<bool>("density");
        for (int trace = 0; trace < 3; ++trace)
            for (bool density : {false, true})
                QTest::newRow(qPrintable(QString("%1-%2").arg(trace).arg(density)))
                    << trace << density;
    }
    void spectralPeaks()
    {
        QFETCH(int, trace);
        QFETCH(bool, density);
        rf::SpectrumPlot plot;
        plot.resize(700, 320);
        auto result = std::make_shared<rf::PreviewResult>();
        result->spectrumStart = 256;
        result->frequencies.resize(64);
        result->spectrum.power.assign(64, 1e-8);
        for (std::size_t bin = 0; bin < 64; ++bin)
            result->frequencies[bin] = (static_cast<double>(bin) - 32) * 0.25 + 0.4;
        for (const auto [bin, power] : {std::pair{15, 0.002}, {16, 0.01}, {17, 0.004},
                                       {43, 0.0004}, {44, 0.001}, {45, 0.0002}})
            result->spectrum.power[static_cast<std::size_t>(bin)] = power;
        if (density)
            for (auto &power : result->spectrum.power)
                power /= 1000;
        rf::ViewSettings view;
        view.absoluteFrequency = true;
        const auto scale = density ? rf::PowerScale::Density : rf::PowerScale::Spectrum;
        plot.setView(view, scale, 1e9);
        auto average = std::make_shared<rf::AverageResult>();
        average->frequencies = result->frequencies;
        average->averagePower = result->spectrum.power;
        average->maxPower = result->spectrum.power;
        average->maxPower[16] *= 2;
        average->validWindows = 10;
        if (trace == 0)
            plot.setPreview(result);
        else
            plot.setAverage(average, trace == 2);
        plot.show();
        auto *action = plot.findChild<QAction *>("showSpectralPeaks");
        QVERIFY(action);
        action->trigger();
        auto *dialog = plot.findChild<QDialog *>("spectralPeaksDialog");
        auto *table = plot.findChild<QTableWidget *>("spectralPeaksTable");
        auto *difference = plot.findChild<QLabel *>("peakDifference");
        auto *range = plot.findChild<QComboBox *>("peaksRange");
        QVERIFY(dialog && table && difference && range);
        QCOMPARE(table->rowCount(), 2);
        QCOMPARE(table->item(0, 1)->text(), QString("16"));
        QCOMPARE(table->item(0, 2)->text(), QString("999999996"));
        QCOMPARE(table->item(1, 2)->text(), QString("1000000003"));
        QVERIFY(table->item(0, 3)->text().toDouble() > 1e9 - 3.6);
        QVERIFY(table->item(0, 4)->text().endsWith(rf::powerUnit(scale)));
        table->selectRow(0);
        table->selectionModel()->select(table->model()->index(1, 0),
                                        QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QVERIFY(difference->text().contains("Δf (bins) = 7 Hz"));
        QVERIFY(difference->text().contains(trace == 2 ? "-13.0 dB" : "-10.0 dB"));
        QVERIFY(!difference->text().contains("unavailable"));
        plot.setView({}, scale, 0);
        QCOMPARE(table->item(0, 2)->text(), QString("-4"));
        QCOMPARE(table->item(1, 2)->text(), QString("3"));
        QCOMPARE(table->selectionModel()->selectedRows().size(), 2);
        plot.setFrequencyRange(-5, -2);
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 1)->text(), QString("16"));
        range->setCurrentIndex(1);
        QCOMPARE(table->rowCount(), 0);
        plot.resetFrequency();
        const auto binPosition = [](int bin) { return QPoint(76 + qRound(bin * 600.0 / 64), 200); };
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, binPosition(10));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, binPosition(24));
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 1)->text(), QString("16"));
        plot.setFrequencyRange(2, 5);
        QCOMPARE(table->rowCount(), 1); // Explicit selection takes priority over the viewport.
        QTest::keyClick(&plot, Qt::Key_Escape);
        QCOMPARE(table->rowCount(), 0);
        range->setCurrentIndex(0);
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 1)->text(), QString("44"));
        plot.resetFrequency();
        table->selectRow(0);
        table->selectionModel()->select(table->model()->index(1, 0),
                                        QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QCoreApplication::processEvents();
        const QRect differenceBody(0, 0, difference->width(), 10000);
        QVERIFY(difference->fontMetrics().boundingRect(
            differenceBody, Qt::TextWordWrap, difference->text()).height() <= difference->height());
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty() && trace == 0 && !density) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(dialog->grab().save(screenshots + "/spectral-peaks-dialog.png"));
            QVERIFY(plot.grab().save(screenshots + "/spectral-peaks-plot.png"));
        }
        const auto withLabels = plot.grab().toImage();
        dialog->close();
        QVERIFY(!dialog->isVisible());
        QVERIFY(plot.grab().toImage() != withLabels);
        auto next = std::make_shared<rf::PreviewResult>(*result);
        next->spectrumStart = 512;
        next->spectrum.power[16] *= 4;
        plot.setPreview(next, false);
        action->trigger();
        QCOMPARE(table->rowCount(), 2);
        QVERIFY(table->item(0, 4)->text().startsWith(density ? "-44.0" : "-14.0"));
        QVERIFY(difference->text().contains("-16.0 dB"));
        auto invalid = std::make_shared<rf::PreviewResult>(*result);
        invalid->spectrum.valid = false;
        plot.setPreview(invalid);
        action->trigger();
        QCOMPARE(table->rowCount(), 0);
        plot.setPreview(result);
        QCOMPARE(table->rowCount(), 2);
        plot.clear();
        QCOMPARE(table->rowCount(), 0);
    }
    void signalAndNoiseBands_data()
    {
        QTest::addColumn<bool>("average");
        QTest::addColumn<bool>("density");
        QTest::newRow("spectrum") << false << false;
        QTest::newRow("PSD") << false << true;
        QTest::newRow("average-spectrum") << true << false;
        QTest::newRow("average-PSD") << true << true;
    }
    void signalAndNoiseBands()
    {
        QFETCH(bool, average);
        QFETCH(bool, density);
        rf::SpectrumPlot plot;
        plot.resize(600, 310);
        const auto scale = density ? rf::PowerScale::Density : rf::PowerScale::Spectrum;
        plot.setView({}, scale, 0);
        auto result = std::make_shared<rf::PreviewResult>();
        result->frequencies = {0, 1000, 2000, 3000, 4000, 5000, 6000};
        result->spectrum.power = {1, 1, 3, 4, 5, 0, 0};
        result->spectrum.enbwHz = 1000;
        if (density)
            for (auto &power : result->spectrum.power)
                power /= 1000;
        auto mean = std::make_shared<rf::AverageResult>();
        mean->frequencies = result->frequencies;
        mean->averagePower = result->spectrum.power;
        mean->maxPower = result->spectrum.power;
        mean->validWindows = 2;
        mean->enbwHz = 1000;
        if (average)
            plot.setAverage(mean, false);
        else
            plot.setPreview(result);
        plot.show();
        auto *signal = plot.findChild<QAction *>("setSignalBand");
        auto *noise = plot.findChild<QAction *>("setNoiseBand");
        QVERIFY(signal && noise);
        QVERIFY(!signal->isEnabled());
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(243, 200));
        QVERIFY(!signal->isEnabled());
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(409, 200));
        QVERIFY(signal->isEnabled());
        signal->trigger();
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(76, 200));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(159, 200));
        noise->trigger();
        const auto measurements = plot.bandMeasurements();
        QCOMPARE(measurements["signal"].toObject()["bandwidth_hz"].toDouble(), 3000.0);
        QCOMPARE(measurements["noise"].toObject()["bandwidth_hz"].toDouble(), 2000.0);
        QVERIFY(std::abs(measurements["snr"].toObject()["snr_db"].toDouble() -
                         10 * std::log10(3.0)) < 1e-12);
        QVERIFY(plot.measurementText().contains("SNR: 4.8 dB"));
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty() && !density) {
            QVERIFY(QDir().mkpath(screenshots));
            const QString name = average ? "/average-snr" : "/spectrum-snr";
            QVERIFY(plot.grab().save(screenshots + name + ".png"));
            plot.resize(360, 180);
            QCoreApplication::processEvents();
            const QRect body(0, 0, plot.width() - 120, 10000);
            const int textHeight = plot.fontMetrics().boundingRect(
                body, Qt::TextWordWrap, plot.measurementText()).height();
            QVERIFY(textHeight <= plot.height() - 86);
            QVERIFY(plot.grab().save(screenshots + name + "-small.png"));
        }
        if (average) {
            plot.setAverage(mean, true);
            QVERIFY(!plot.bandMeasurements()["snr"].toObject()["available"].toBool());
            plot.setAverage(mean, false);
        } else {
            auto next = std::make_shared<rf::PreviewResult>(*result);
            for (auto &power : next->spectrum.power)
                power *= 2;
            plot.setPreview(next, false);
            QVERIFY(std::abs(plot.bandMeasurements()["snr"].toObject()["snr_db"].toDouble() -
                             10 * std::log10(3.0)) < 1e-12);
        }
        plot.findChild<QAction *>("clearPowerBands")->trigger();
        QVERIFY(plot.minimumHeight() >= 180); // The retained selection includes the OBW readout.
        QVERIFY(!plot.bandMeasurements().contains("snr"));
        QVERIFY(!plot.measurementText().isEmpty());
        QTest::keyClick(&plot, Qt::Key_Escape);
        QVERIFY(plot.bandMeasurements().isEmpty());
        QVERIFY(!signal->isEnabled());
    }
    void waterfallNavigation_data()
    {
        QTest::addColumn<bool>("complex");
        QTest::newRow("complex") << true;
        QTest::newRow("real") << false;
    }
    void waterfallNavigation()
    {
        QFETCH(bool, complex);
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {100, 2800};
        result->frequencies = complex ? std::vector<double>{-20, -10, 0, 10, 20}
                                     : std::vector<double>{0, 10, 20, 30, 40};
        result->columns = 5;
        result->rowStarts = {100, 200, 400, 800, 1200, 1600, 2000, 2400};
        for (int row = 0; row < 8; ++row)
            for (int column = 0; column < 5; ++column)
                result->waterfall.push_back(std::pow(10.0, (-40 + row * 4 + column) / 10.0));
        plot.setPreview(result, 100);
        rf::ViewSettings view;
        view.autoRange = false;
        view.colorMin = -40;
        view.colorMax = 0;
        view.palette = "Grayscale";
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.setFrameCursor(std::nullopt, true);
        plot.show();
        QSignalSpy ranges(&plot, &rf::WaterfallPlot::frequencyRangeChanged);
        QSignalSpy clicked(&plot, &rf::WaterfallPlot::frameClicked);
        QSignalSpy hovered(&plot, &rf::WaterfallPlot::frameHovered);
        const auto wheel = [&plot](const QPoint &position, int delta,
                                  Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            QWheelEvent event(position, plot.mapToGlobal(position), {}, QPoint(0, delta),
                              Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
            QApplication::sendEvent(&plot, &event);
        };
        wheel(QPoint(10, 10), 120);
        wheel(QPoint(326, 152), 0);
        QCOMPARE(ranges.count(), 0);
        wheel(QPoint(326, 152), 120);
        wheel(QPoint(326, 152), 120);
        const double fullLeft = complex ? -20 : 0;
        const double fullSpan = complex ? 50 : 40;
        QCOMPARE(ranges.count(), 0);
        QCOMPARE(plot.frequencyRange(), std::make_pair(fullLeft, fullLeft + fullSpan));
        wheel(QPoint(326, 152), 120, Qt::ControlModifier);
        wheel(QPoint(326, 152), 120, Qt::ControlModifier);
        QCOMPARE(ranges.count(), 2);
        QVERIFY(std::abs(ranges.last().at(0).toDouble() - (fullLeft + fullSpan * 0.18)) < 1e-9);
        QVERIFY(std::abs(ranges.last().at(1).toDouble() - (fullLeft + fullSpan * 0.82)) < 1e-9);
        // The pointer stays on the middle row; the visible top now starts at row 1.
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{1200});
        moveMouse(&plot, QPoint(326, 33));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{200});
        QCOMPARE(plot.grab().toImage().pixelColor(326, 33), QColor(38, 38, 38));

        QTest::mousePress(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 152));
        hovered.clear();
        moveMouse(&plot, QPoint(426, 212), Qt::LeftButton);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(426, 212));
        QCOMPARE(clicked.count(), 0);
        QCOMPARE(hovered.count(), 0);
        QVERIFY(std::abs(ranges.last().at(0).toDouble() - (fullLeft + fullSpan * 0.052)) < 1e-9);
        moveMouse(&plot, QPoint(326, 33));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{100});
        moveMouse(&plot, QPoint(326, 271));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{1600});

        // Pan beyond both ends: the viewport stays within available bins and rows.
        QTest::mousePress(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 152));
        moveMouse(&plot, QPoint(-1000, -1000), Qt::LeftButton);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(-1000, -1000));
        QVERIFY(std::abs(ranges.last().at(1).toDouble() - (fullLeft + fullSpan)) < 1e-9);
        moveMouse(&plot, QPoint(326, 271));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{2400});
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 152));
        QCOMPARE(clicked.count(), 1);
        // Small pointer jitter is still a click, not a pan.
        const auto rangeCount = ranges.count();
        QTest::mousePress(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 152));
        moveMouse(&plot, QPoint(327, 153), Qt::LeftButton);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(327, 153));
        QCOMPARE(clicked.count(), 2);
        QCOMPARE(ranges.count(), rangeCount);

        for (int step = 0; step < 30; ++step) {
            wheel(QPoint(326, 152), 120);
            wheel(QPoint(326, 152), 120, Qt::ControlModifier);
        }
        QVERIFY(std::abs(ranges.last().at(1).toDouble() - ranges.last().at(0).toDouble() - 10) < 1e-9);
        moveMouse(&plot, QPoint(326, 33));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{1200});
        moveMouse(&plot, QPoint(326, 271));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{1600});
        for (int step = 0; step < 30; ++step) {
            wheel(QPoint(326, 152), -120);
            wheel(QPoint(326, 152), -120, Qt::ControlModifier);
        }
        QCOMPARE(ranges.last().at(0).toDouble(), fullLeft);
        QCOMPARE(ranges.last().at(1).toDouble(), fullLeft + fullSpan);
        moveMouse(&plot, QPoint(326, 33));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{100});
        moveMouse(&plot, QPoint(326, 271));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{2400});
        plot.clear();
        ranges.clear();
        wheel(QPoint(326, 152), 120);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 152));
        QCOMPARE(ranges.count(), 0);
        QCOMPARE(clicked.count(), 2);
    }
    void waterfallTimeOnlyPan()
    {
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {0, 800};
        result->frequencies = {-20, -10, 0, 10, 20};
        result->columns = 5;
        result->rowStarts = {0, 100, 200, 300, 400, 500, 600, 700};
        result->waterfall.assign(40, 0.01);
        plot.setPreview(result, 100);
        plot.setFrequencyRange(-11, 21);
        plot.show();
        const QPoint center(326, 152);
        for (int step = 0; step < 2; ++step) {
            QWheelEvent event(center, plot.mapToGlobal(center), {}, QPoint(0, 120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(&plot, &event);
        }
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(326, 82));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(326, 222));
        const auto measurement = plot.measurementText();
        QVERIFY(measurement.contains("Duration: 3 s"));
        QSignalSpy ranges(&plot, &rf::WaterfallPlot::frequencyRangeChanged);
        QSignalSpy clicked(&plot, &rf::WaterfallPlot::frameClicked);
        QSignalSpy hovered(&plot, &rf::WaterfallPlot::frameHovered);
        QSignalSpy cursor(&plot, &rf::WaterfallPlot::cursorChanged);
        // Select time at press, then release Ctrl before the diagonal drag finishes.
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ControlModifier, center);
        moveMouse(&plot, center + QPoint(100, 60), Qt::LeftButton);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, center + QPoint(100, 60));
        QCOMPARE(ranges.count(), 0);
        QCOMPARE(clicked.count(), 0);
        QCOMPARE(hovered.count(), 0);
        QCOMPARE(plot.measurementText(), measurement);
        moveMouse(&plot, QPoint(76, 33));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{0});
        QVERIFY(cursor.last().at(0).toString().contains("· -11 Hz ·"));
        moveMouse(&plot, QPoint(76, 271));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{500});
        // Horizontal motion has no effect; time still clamps at the preview bounds.
        for (const auto offset : {QPoint(80, 0), QPoint(-1000, -1000), QPoint(1000, 1000)}) {
            QTest::mousePress(&plot, Qt::LeftButton, Qt::ControlModifier, center);
            moveMouse(&plot, center + offset, Qt::LeftButton, Qt::ControlModifier);
            QTest::mouseRelease(&plot, Qt::LeftButton, Qt::ControlModifier, center + offset);
            moveMouse(&plot, QPoint(76, 271));
            QCOMPARE(hovered.last().at(0).toULongLong(),
                     offset.y() < 0 ? std::uint64_t{700} : std::uint64_t{500});
            QVERIFY(cursor.last().at(0).toString().contains("· -11 Hz ·"));
        }
        QCOMPARE(ranges.count(), 0);
        QCOMPARE(clicked.count(), 0);
        QCOMPARE(plot.measurementText(), measurement);
    }
    void waterfallNavigationMeasurements()
    {
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {0, 800};
        result->frequencies = {-20, -10, 0, 10, 20};
        result->columns = 5;
        result->rowStarts = {0, 100, 200, 300, 400, 500, 600, 700};
        result->waterfall.assign(40, 0.01);
        plot.setPreview(result, 100);
        plot.show();
        const auto wheel = [&plot] {
            const QPoint position(326, 152);
            QWheelEvent event(position, plot.mapToGlobal(position), {}, QPoint(0, 120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(&plot, &event);
        };
        wheel();
        wheel();
        const auto position = [](int row, double top = 1.44) {
            return QPoint(326, qRound(32 + (row + 0.5 - top) / 5.12 * 240));
        };
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, position(2));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, position(5));
        QVERIFY(plot.measurementText().contains("Duration: 3 s"));
        const auto text = plot.measurementText();
        QSignalSpy clicked(&plot, &rf::WaterfallPlot::frameClicked);
        QSignalSpy selected(&plot, &rf::WaterfallPlot::frameSelected);
        QTest::mousePress(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 152));
        moveMouse(&plot, QPoint(376, 172), Qt::LeftButton);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(376, 172));
        QCOMPARE(plot.measurementText(), text);
        QCOMPARE(clicked.count(), 0);
        const double top = 1.44 - 20.0 / 240 * 5.12;
        const auto image = plot.grab().toImage();
        for (const auto row : {2, 5}) {
            const int y = position(row, top).y();
            QVERIFY(image.pixelColor(550, y - 1) == QColor("#ffd166") ||
                    image.pixelColor(550, y) == QColor("#ffd166"));
        }
        shiftDrag(&plot, position(3, top), position(4, top));
        QVERIFY(plot.measurementRange());
        QCOMPARE(plot.measurementRange()->begin, std::uint64_t{300});
        QCOMPARE(plot.measurementRange()->end, std::uint64_t{600});
        QSignalSpy ranges(&plot, &rf::WaterfallPlot::frequencyRangeChanged);
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ShiftModifier, position(3, top));
        wheel();
        QCOMPARE(ranges.count(), 0); // A wheel cannot move the viewport while editing a marker.
        moveMouse(&plot, position(2, top), Qt::LeftButton, Qt::ShiftModifier);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::ShiftModifier, position(2, top));
        QCOMPARE(plot.measurementRange()->begin, std::uint64_t{200});
        QTest::keyClick(&plot, Qt::Key_Escape);
        QTest::mouseDClick(&plot, Qt::LeftButton, Qt::NoModifier, position(4, top));
        QCOMPARE(selected.count(), 1);
        QCOMPARE(selected.last().at(0).toULongLong(), std::uint64_t{400});
        plot.setPreview(result, 100);
        QSignalSpy hovered(&plot, &rf::WaterfallPlot::frameHovered);
        moveMouse(&plot, rowPosition(plot, 0, 8));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{0});
    }
    void waterfallMeasurement_data()
    {
        spectrumMeasurement_data();
    }
    void waterfallMeasurement()
    {
        QFETCH(bool, shiftEnd);
        const auto endModifiers = shiftEnd ? Qt::ShiftModifier : Qt::NoModifier;
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        constexpr std::uint64_t begin = 9'007'199'254'740'993;
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {begin, begin + 2000};
        result->frequencies = {-1, 0, 1};
        result->columns = 3;
        result->rowStarts = {begin, begin + 1, begin + 1000};
        result->waterfall.assign(9, 0.01);
        result->sampled = true;
        plot.setPreview(result, 2.5);
        plot.show();
        QSignalSpy clicked(&plot, &rf::WaterfallPlot::frameClicked);
        QSignalSpy selected(&plot, &rf::WaterfallPlot::frameSelected);
        QSignalSpy hovered(&plot, &rf::WaterfallPlot::frameHovered);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 1, 3));
        QVERIFY(plot.isMeasuring());
        hovered.clear();
        moveMouse(&plot, rowPosition(plot, 0, 3));
        QCOMPARE(hovered.count(), 0);
        QTest::mouseClick(&plot, Qt::LeftButton, endModifiers, rowPosition(plot, 0, 3));
        QVERIFY(!plot.isMeasuring());
        QVERIFY(plot.measurementText().contains("Duration: 400 ms"));
        QVERIFY(plot.measurementText().contains("1 frames"));
        QVERIFY(plot.measurementText().contains(QString::number(begin + 1)));
        QVERIFY(plot.measurementRange());
        QCOMPARE(plot.measurementRange()->begin, begin);
        QCOMPARE(plot.measurementRange()->end, begin + 1);
        QCOMPARE(clicked.count(), 0);
        QCOMPARE(selected.count(), 0);
        const auto text = plot.measurementText();
        rf::ViewSettings view;
        view.palette = "Inferno";
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.setFrequencyRange(-0.5, 0.5);
        plot.resize(420, 230);
        QCOMPARE(plot.measurementText(), text);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&plot, &leave);
        QCOMPARE(plot.measurementText(), text);
        QTest::keyClick(&plot, Qt::Key_Escape);
        QVERIFY(plot.measurementText().isEmpty());
        plot.resize(600, 310);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 0, 3));
        QTest::mouseDClick(&plot, Qt::LeftButton, endModifiers, rowPosition(plot, 2, 3));
        QVERIFY(!plot.isMeasuring());
        QVERIFY(plot.measurementText().contains("Duration: 400 s"));
        QCOMPARE(selected.count(), 0);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(plot.grab().save(screenshots + "/waterfall-measurement.png"));
            plot.resize(360, 210);
            QVERIFY(plot.grab().save(screenshots + "/waterfall-measurement-small.png"));
        }
        plot.setPreview(result, 2.5);
        QVERIFY(plot.measurementText().isEmpty());
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, QPoint(10, 10));
        QVERIFY(!plot.isMeasuring());
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 1, 3));
        QTest::mouseClick(&plot, Qt::LeftButton, endModifiers, rowPosition(plot, 1, 3));
        QVERIFY(!plot.isMeasuring());
        QVERIFY(plot.measurementText().contains("Duration: 0 s"));
        QCOMPARE(clicked.count(), 0);
        QCOMPARE(selected.count(), 0);
        plot.clear();
        QVERIFY(plot.measurementText().isEmpty());
    }
    void waterfallMeasurementEditing_data()
    {
        spectrumMeasurementEditing_data();
    }
    void waterfallMeasurementEditing()
    {
        QFETCH(bool, reversed);
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        constexpr std::uint64_t begin = 9'007'199'254'740'993;
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {begin, begin + 200};
        result->frequencies = {-1, 0, 1};
        result->columns = 3;
        result->rowStarts = {begin, begin + 1, begin + 10, begin + 20, begin + 40, begin + 100};
        result->waterfall.assign(18, 0.01);
        result->sampled = true;
        plot.setPreview(result, 2.5);
        plot.show();
        const auto first = rowPosition(plot, reversed ? 3 : 1, 6);
        const auto last = rowPosition(plot, reversed ? 1 : 3, 6);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, first);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, last);
        QVERIFY(plot.measurementText().contains("Duration: 7.6 s"));
        QSignalSpy clicked(&plot, &rf::WaterfallPlot::frameClicked);
        QSignalSpy selected(&plot, &rf::WaterfallPlot::frameSelected);
        QSignalSpy hovered(&plot, &rf::WaterfallPlot::frameHovered);
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 2, 6));
        QVERIFY(plot.isMeasuring());
        hovered.clear();
        moveMouse(&plot, rowPosition(plot, 3, 6), Qt::LeftButton, Qt::ShiftModifier);
        // Equal row span, different duration because timestamps are irregular.
        QVERIFY(plot.measurementText().contains("Duration: 12 s"));
        QCOMPARE(hovered.count(), 0);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 3, 6));
        QVERIFY(!plot.isMeasuring());
        shiftDrag(&plot, rowPosition(plot, 2, 6), rowPosition(plot, 0, 6));
        QVERIFY(plot.measurementText().contains("Duration: 16 s"));
        shiftDrag(&plot, rowPosition(plot, 4, 6), rowPosition(plot, 5, 6));
        QVERIFY(plot.measurementText().contains("Duration: 40 s"));
        shiftDrag(&plot, rowPosition(plot, 0, 6), rowPosition(plot, 5, 6));
        QVERIFY(plot.measurementText().contains("Duration: 0 s"));
        shiftDrag(&plot, rowPosition(plot, 5, 6), rowPosition(plot, 3, 6));
        QVERIFY(plot.measurementText().contains("Duration: 32 s"));
        shiftDrag(&plot, rowPosition(plot, 4, 6), QPoint(100, -100));
        QVERIFY(plot.measurementText().contains("Duration: 4 s"));
        shiftDrag(&plot, rowPosition(plot, 1, 6), QPoint(100, 500));
        QVERIFY(plot.measurementText().contains("Duration: 32 s"));
        QCOMPARE(clicked.count(), 0);
        QCOMPARE(selected.count(), 0);
        // Clearing during a marker drag must also release the interaction lock.
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 5, 6));
        moveMouse(&plot, rowPosition(plot, 4, 6), Qt::LeftButton, Qt::ShiftModifier);
        QTest::keyClick(&plot, Qt::Key_Escape);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 4, 6));
        QVERIFY(!plot.isMeasuring());
        QVERIFY(plot.measurementText().isEmpty());
    }
    void waterfallSelectionAverage_data()
    {
        QTest::addColumn<bool>("reversed");
        QTest::newRow("forward") << false;
        QTest::newRow("reverse") << true;
    }
    void waterfallSelectionAverage()
    {
        QFETCH(bool, reversed);
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto *average = window.findChild<QPushButton *>("averageWaterfallSelection");
        QVERIFY(average);
        QVERIFY(!average->isEnabled());
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {8, 32, 64, 96, 112}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *start = window.findChild<QLineEdit *>("selectionStart");
        auto *end = window.findChild<QLineEdit *>("selectionEnd");
        const auto preview = window.previewResult();
        const auto range = window.selectedRange();
        QSignalSpy displayed(&window, &rf::MainWindow::analysisDisplayed);
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        const auto first = rowPosition(*waterfall, reversed ? 3 : 1, 5);
        const auto last = rowPosition(*waterfall, reversed ? 1 : 3, 5);
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier, first);
        QCOMPARE(start->text(), reversed ? "768" : "256");
        QCOMPARE(end->text(), start->text());
        moveMouse(waterfall, last);
        QCOMPARE(start->text(), "256");
        QCOMPARE(end->text(), "768");
        QVERIFY(!average->isEnabled());
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier, last);
        QVERIFY(average->isEnabled());
        QCOMPARE(window.selectedRange(), range);
        QCOMPARE(window.previewResult(), preview);
        QVERIFY(!window.isBusy());
        QCOMPARE(displayed.count(), 0);
        // This button averages the marked interval, independently of edited draft fields.
        start->setText("0");
        end->setText("1280");
        QTest::mouseClick(average, Qt::LeftButton);
        QVERIFY(window.isBusy());
        auto *averageDock = window.findChild<QDockWidget *>("averageDock");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() &&
                                    averageDock->findChild<QLabel *>()->text().contains(
                                        "frames [256, 768)\n2 valid"),
                                10000);
        auto *averagePlot = averageDock->findChild<rf::SpectrumPlot *>();
        QSignalSpy cursor(averagePlot, &rf::SpectrumPlot::cursorChanged);
        const auto binPower = [&](int frequency) {
            const int x = 76 + qFloor((frequency + 128) / 256.0 * (averagePlot->width() - 100));
            moveMouse(averagePlot, QPoint(x, 100));
            if (cursor.isEmpty())
                return qQNaN();
            const auto text = cursor.last().at(0).toString();
            if (!text.contains(QString("· %1 Hz ·").arg(frequency)))
                return qQNaN();
            return text.split(" · ").at(2).split(' ').first().toDouble();
        };
        QVERIFY(binPower(32) > -10);
        QVERIFY(binPower(64) > -10);
        QVERIFY(binPower(8) < -60);
        QCOMPARE(errors.count(), 0);
        QCOMPARE(window.selectedRange(), range);
        QCOMPARE(window.previewResult(), preview);
        QVERIFY(!waterfall->measurementText().isEmpty());
        QVERIFY(average->isEnabled());
        shiftDrag(waterfall, rowPosition(*waterfall, 2, 5), rowPosition(*waterfall, 3, 5));
        QCOMPARE(start->text(), "512");
        QCOMPARE(end->text(), "1024");
        QTest::mousePress(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 4, 5));
        QVERIFY(!average->isEnabled());
        moveMouse(waterfall, rowPosition(*waterfall, 3, 5), Qt::LeftButton, Qt::ShiftModifier);
        QCOMPARE(end->text(), "768");
        QTest::mouseRelease(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                            rowPosition(*waterfall, 3, 5));
        QVERIFY(average->isEnabled());
        QCOMPARE(window.selectedRange(), range);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty() && !reversed) {
            QVERIFY(QDir().mkpath(screenshots));
            auto *controls = window.findChild<QDockWidget *>("controlsDock")
                                 ->findChild<QScrollArea *>();
            controls->ensureWidgetVisible(average);
            QVERIFY(window.grab().save(screenshots + "/waterfall-selection-average.png"));
        }
        QTest::keyClick(waterfall, Qt::Key_Escape);
        QVERIFY(!average->isEnabled());
        QCOMPARE(window.selectedRange(), range);
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 1, 5));
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 1, 5));
        QVERIFY(!average->isEnabled()); // Zero-duration measurements have no FFT window.
        QTest::keyClick(waterfall, Qt::Key_Escape);
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier, first);
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier, last);
        QTest::mouseClick(window.findChild<QPushButton *>("applySelection"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(window.selectedRange(), (rf::FrameRange{256, 768}));
        QVERIFY(!average->isEnabled());
        QVERIFY(waterfall->measurementText().isEmpty());
        auto *overlap = window.findChild<QSpinBox *>();
        QVERIFY(overlap);
        overlap->setValue(50);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(window.previewResult()->rowStarts.size(), std::size_t{3});
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 0, 3));
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 1, 3));
        QCOMPARE(start->text(), "256");
        QCOMPARE(end->text(), "384");
        QVERIFY(!average->isEnabled()); // A nonempty interval can still be shorter than the FFT.
        shiftDrag(waterfall, rowPosition(*waterfall, 1, 3), rowPosition(*waterfall, 2, 3));
        QVERIFY(average->isEnabled());
        auto *fft = window.findChild<QComboBox *>("fftSize");
        fft->setCurrentIndex(fft->findData(512));
        QVERIFY(!average->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QVERIFY(!waterfall->measurementRange());
        window.openRecording(toneRecording(directory.filePath("new.iq"), {8, 32, 64, 96}));
        QVERIFY(!average->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QVERIFY(!waterfall->measurementRange());
    }
    void measurementsPreserveFrameFreeze_data()
    {
        QTest::addColumn<bool>("frozen");
        QTest::newRow("following") << false;
        QTest::newRow("frozen") << true;
    }
    void measurementsPreserveFrameFreeze()
    {
        QFETCH(bool, frozen);
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.findChild<QDockWidget *>("waveformDock")->show();
        window.show();
        QTest::mouseMove(&window, QPoint(5, 5));
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {32, 64, 96}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        auto *spectrum = window.findChild<rf::SpectrumPlot *>("spectrumPlot");
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *waveform = window.findChild<rf::WaveformPlot *>("waveformPlot");
        const auto range = window.selectedRange();
        if (frozen)
            QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier,
                              rowPosition(*waterfall, 0, 3));
        // Submit a hover before starting: its queued result must be invalidated.
        moveMouse(waterfall, rowPosition(*waterfall, 1, 3));
        QTest::mouseClick(spectrum, Qt::LeftButton, Qt::ShiftModifier, QPoint(100, 100));
        const auto held = window.spectrumResult();
        moveMouse(waterfall, rowPosition(*waterfall, 2, 3));
        moveMouse(waveform, waveformRowPosition(*waveform, 2, 3));
        QTest::qWait(100);
        QCOMPARE(window.spectrumResult(), held);
        QTest::mouseClick(spectrum, Qt::LeftButton, Qt::NoModifier, QPoint(200, 100));
        QVERIFY(!spectrum->measurementText().isEmpty());
        moveMouse(waterfall, rowPosition(*waterfall, 2, 3));
        if (frozen) {
            QTest::qWait(100);
            QCOMPARE(window.spectrumResult(), held);
        } else
            QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart,
                                      std::uint64_t{512}, 10000);
        QVERIFY(!spectrum->measurementText().isEmpty());
        // Moving the completed band holds the source frame throughout the drag.
        QTest::mousePress(spectrum, Qt::LeftButton, Qt::ShiftModifier, QPoint(150, 100));
        QVERIFY(spectrum->isMeasuring());
        const auto editingHeld = window.spectrumResult();
        moveMouse(waveform, waveformRowPosition(*waveform, 1, 3));
        moveMouse(spectrum, QPoint(175, 100), Qt::LeftButton, Qt::ShiftModifier);
        QTest::qWait(100);
        QCOMPARE(window.spectrumResult(), editingHeld);
        QTest::mouseRelease(spectrum, Qt::LeftButton, Qt::ShiftModifier, QPoint(175, 100));
        QVERIFY(!spectrum->isMeasuring());
        // Duration selection also suspends waveform-driven updates and never seeks.
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 0, 3));
        const auto durationHeld = window.spectrumResult();
        moveMouse(waveform, waveformRowPosition(*waveform, 1, 3));
        QTest::qWait(100);
        QCOMPARE(window.spectrumResult(), durationHeld);
        QTest::mouseDClick(waterfall, Qt::LeftButton, Qt::NoModifier,
                           rowPosition(*waterfall, 2, 3));
        QVERIFY(waterfall->measurementText().contains("Duration: 2 s"));
        QCOMPARE(window.selectedRange(), range);
        QTest::mousePress(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 2, 3));
        QVERIFY(waterfall->isMeasuring());
        moveMouse(waveform, waveformRowPosition(*waveform, 0, 3));
        moveMouse(waterfall, rowPosition(*waterfall, 1, 3), Qt::LeftButton, Qt::ShiftModifier);
        QTest::qWait(100);
        QCOMPARE(window.spectrumResult(), durationHeld);
        QVERIFY(waterfall->measurementText().contains("Duration: 1 s"));
        QTest::mouseRelease(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                            rowPosition(*waterfall, 1, 3));
        QVERIFY(!waterfall->isMeasuring());
        moveMouse(waterfall, rowPosition(*waterfall, 1, 3));
        if (frozen) {
            QTest::qWait(100);
            QCOMPARE(window.spectrumResult(), durationHeld);
        } else
            QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart,
                                      std::uint64_t{256}, 10000);
        // A new gesture in the other plot cancels an unfinished selection.
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::ShiftModifier,
                          rowPosition(*waterfall, 0, 3));
        QVERIFY(waterfall->isMeasuring());
        QTest::mouseClick(spectrum, Qt::LeftButton, Qt::ShiftModifier, QPoint(100, 100));
        QVERIFY(!waterfall->isMeasuring());
        QVERIFY(waterfall->measurementText().isEmpty());
        QTest::keyClick(spectrum, Qt::Key_Escape);
        moveMouse(waterfall, rowPosition(*waterfall, 2, 3));
        if (!frozen)
            QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart,
                                      std::uint64_t{512}, 10000);
        window.findChild<QLineEdit *>("selectionEnd")->setText("512");
        QTest::mouseClick(window.findChild<QPushButton *>("applySelection"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        QVERIFY(spectrum->measurementText().isEmpty());
        QVERIFY(waterfall->measurementText().isEmpty());
    }
    void waveformFrameCursor()
    {
        rf::WaveformPlot plot;
        plot.resize(600, 310);
        plot.show();
        auto result = std::make_shared<rf::WaveformResult>();
        constexpr std::uint64_t begin = 9'007'199'254'740'993;
        result->range = {begin, begin + 1000};
        result->points = {{begin, begin + 333}, {begin + 333, begin + 666},
                          {begin + 666, begin + 1000}};
        result->complete = true;
        plot.setWaveform(result, 256, rf::SampleKind::Complex);
        QTest::mouseMove(&plot, QPoint(10, 10));
        const auto original = plot.grab().toImage();
        plot.setFrameCursor(begin + 500, false);
        const auto highlighted = plot.grab().toImage();
        for (int x = 76; x < 576; ++x)
            QCOMPARE(highlighted.pixelColor(x, 100) != original.pixelColor(x, 100),
                     x == 325 || x == 326);
        for (int y = 32; y < 272; ++y)
            QVERIFY(highlighted.pixelColor(326, y) != original.pixelColor(326, y));
        plot.setFrameCursor(begin + 500, true);
        const auto frozen = plot.grab().toImage();
        QTest::mouseMove(&plot, QPoint(500, 60));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&plot, &leave);
        QCOMPARE(plot.grab().toImage(), frozen);
        plot.setFrameCursor(begin + 500, false);
        QApplication::sendEvent(&plot, &leave);
        QCOMPARE(plot.grab().toImage(), original);
        QSignalSpy clicked(&plot, &rf::WaveformPlot::frameClicked);
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 60));
        QCOMPARE(clicked.count(), 1);
        QCOMPARE(clicked.last().at(0).toULongLong(), begin + 333);
        QTest::mouseClick(&plot, Qt::RightButton, Qt::NoModifier, QPoint(326, 60));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        QCOMPARE(clicked.count(), 1);
    }
    void sharedFrameFreeze_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("docked") << false;
        QTest::newRow("floating") << true;
    }
    void sharedFrameFreeze()
    {
        QFETCH(bool, floating);
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.findChild<QDockWidget *>("waveformDock")->show();
        window.show();
        QTest::mouseMove(&window, QPoint(5, 5));
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {8, 32, 64}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        auto *waveform = window.findChild<rf::WaveformPlot *>("waveformPlot");
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        if (floating) {
            window.findChild<QDockWidget *>("waveformDock")->setFloating(true);
            QTest::qWait(20);
        }
        const auto waveformOriginal = waveform->grab().toImage();
        const auto waterfallOriginal = waterfall->grab().toImage();
        moveMouse(waveform, waveformRowPosition(*waveform, 1, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{256},
                                  10000);
        const int markerX = 76 + qRound((waveform->width() - 100) / 3.0);
        const auto waterfallPosition = rowPosition(*waterfall, 1, 3);
        QVERIFY(waveform->grab().toImage().pixelColor(markerX, 40) !=
                waveformOriginal.pixelColor(markerX, 40));
        QVERIFY(waterfall->grab().toImage().pixelColor(200, waterfallPosition.y()) !=
                waterfallOriginal.pixelColor(200, waterfallPosition.y()));
        QTest::mouseClick(waveform, Qt::LeftButton, Qt::NoModifier,
                          waveformRowPosition(*waveform, 2, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{512},
                                  10000);
        const auto spectrumFrozen = window.spectrumResult();
        const auto waveformFrozen = waveform->grab().toImage();
        const auto waterfallFrozen = waterfall->grab().toImage();
        moveMouse(waterfall, rowPosition(*waterfall, 0, 3));
        moveMouse(waveform, waveformRowPosition(*waveform, 0, 3));
        QTest::mouseClick(waterfall, Qt::RightButton, Qt::NoModifier,
                          rowPosition(*waterfall, 0, 3));
        QTest::mouseClick(waveform, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(waterfall, &leave);
        QApplication::sendEvent(waveform, &leave);
        QTest::qWait(50);
        QCOMPARE(window.spectrumResult(), spectrumFrozen);
        QCOMPARE(waveform->grab().toImage(), waveformFrozen);
        QCOMPARE(waterfall->grab().toImage(), waterfallFrozen);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty() && !floating) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/frame-freeze.png"));
        }
        // Either plot can release a freeze made in the other plot.
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier,
                          rowPosition(*waterfall, 1, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{256},
                                  10000);
        moveMouse(waveform, waveformRowPosition(*waveform, 0, 3));
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier,
                          rowPosition(*waterfall, 0, 3));
        moveMouse(waveform, waveformRowPosition(*waveform, 2, 3));
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
        QTest::mouseClick(waveform, Qt::LeftButton, Qt::NoModifier,
                          waveformRowPosition(*waveform, 2, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{512},
                                  10000);
        moveMouse(waterfall, rowPosition(*waterfall, 1, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{256},
                                  10000);
        QApplication::sendEvent(waterfall, &leave);
        QCOMPARE(waveform->grab().toImage(), waveformOriginal);
        QCOMPARE(waterfall->grab().toImage(), waterfallOriginal);
        // Freezing a new row also protects a still-pending FFT from later moves.
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier,
                          rowPosition(*waterfall, 2, 3));
        moveMouse(waveform, waveformRowPosition(*waveform, 0, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{512},
                                  10000);
        window.findChild<QLineEdit *>("selectionStart")->setText("0");
        window.findChild<QLineEdit *>("selectionEnd")->setText("512");
        QTest::mouseClick(window.findChild<QPushButton *>("applySelection"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        moveMouse(waveform, waveformRowPosition(*waveform, 1, 2));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{256},
                                  10000);
        QSignalSpy seeks(waveform, &rf::WaveformPlot::frameSelected);
        QTest::mouseDClick(waveform, Qt::LeftButton, Qt::NoModifier,
                           waveformRowPosition(*waveform, 0, 2));
        QCOMPARE(seeks.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
    }
    void waveformZoomBounds()
    {
        rf::WaveformPlot plot;
        plot.resize(600, 310);
        plot.show();
        auto result = std::make_shared<rf::WaveformResult>();
        constexpr std::uint64_t begin = 9'007'199'254'740'993;
        const rf::FrameRange entire{begin, begin + 8};
        result->range = entire;
        result->complete = true;
        for (std::uint64_t frame = begin; frame < entire.end; ++frame)
            result->points.push_back({frame, frame + 1, 0.5, 0.5, -0.5, -0.5, 0.7, 0.7, true});
        plot.setWaveform(result, 100000000, rf::SampleKind::Complex);
        const QPoint center(326, 60);
        for (int step = 0; step < 8; ++step) {
            QWheelEvent zoom(center, plot.mapToGlobal(center), {}, QPoint(0, 120),
                             Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(&plot, &zoom);
        }
        QCOMPARE(plot.viewport().size(), std::uint64_t{1});
        QVERIFY(plot.viewport().begin >= begin && plot.viewport().end <= entire.end);
        QSignalSpy hovered(&plot, &rf::WaveformPlot::frameHovered);
        moveMouse(&plot, center);
        QCOMPARE(hovered.last().at(0).toULongLong(), plot.viewport().begin);
        QWheelEvent zoomOut(center, plot.mapToGlobal(center), {}, QPoint(0, -120),
                            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&plot, &zoomOut);
        QCOMPARE(plot.viewport().size(), std::uint64_t{2});
        QSignalSpy clicks(&plot, &rf::WaveformPlot::frameClicked);
        QTest::mousePress(&plot, Qt::LeftButton, Qt::NoModifier, center);
        moveMouse(&plot, QPoint(-10000, 60), Qt::LeftButton);
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(-10000, 60));
        QCOMPARE(plot.viewport().end, entire.end);
        QCOMPARE(clicks.count(), 0);
        plot.setViewport({0, 2});
        QCOMPARE(plot.viewport(), (rf::FrameRange{begin, begin + 2}));
        plot.setViewport({entire.end, entire.end + 2});
        QCOMPARE(plot.viewport(), (rf::FrameRange{entire.end - 2, entire.end}));
        plot.setTimeRange(entire);
        QCOMPARE(plot.viewport(), entire);
    }
    void waveformZoomIsIndependent()
    {
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 1024;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.findChild<QDockWidget *>("waveformDock")->show();
        window.show();
        window.openRecording(toneRecording(directory.filePath("tones.iq"), std::vector<int>(2048, 8)));
        auto *waveform = window.findChild<rf::WaveformPlot *>("waveformPlot");
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && waveform->snapshot(), 10000);
        const auto fullRange = waterfall->viewport();
        const auto analysisRange = window.selectedRange();
        const QPoint center(76 + (waveform->width() - 100) / 2, 60);
        for (int step = 0; step < 40; ++step) {
            QWheelEvent zoom(center, waveform->mapToGlobal(center), {}, QPoint(0, 120),
                             Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(waveform, &zoom);
        }
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot()->range.size() < 128, 3000);
        const auto zoomed = waveform->snapshot();
        QVERIFY(zoomed->complete);
        QCOMPARE(waterfall->viewport(), fullRange);
        QCOMPARE(window.selectedRange(), analysisRange);
        QCOMPARE(zoomed->points.size(), zoomed->range.size());
        for (const auto &point : zoomed->points) {
            QCOMPARE(point.last, point.first + 1);
            const double phase = 2 * std::numbers::pi * 8 * (point.first % 256) / 256;
            QCOMPARE(point.minI, std::round(16000 * std::cos(phase)) / 32768);
            QCOMPARE(point.minQ, std::round(16000 * std::sin(phase)) / 32768);
        }
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/waveform-iq-samples.png"));
        }
        QSignalSpy clicks(waveform, &rf::WaveformPlot::frameClicked);
        QTest::mousePress(waveform, Qt::LeftButton, Qt::NoModifier, center);
        moveMouse(waveform, center + QPoint(180, 0), Qt::LeftButton);
        QTest::mouseRelease(waveform, Qt::LeftButton, Qt::NoModifier, center + QPoint(180, 0));
        QVERIFY(waveform->viewport().begin < zoomed->range.begin);
        QCOMPARE(clicks.count(), 0);
        QCOMPARE(waterfall->viewport(), fullRange);
        QTRY_COMPARE_WITH_TIMEOUT(waveform->snapshot()->range, waveform->viewport(), 3000);

        const rf::FrameRange local{1000, 201000};
        waveform->setViewport(local);
        QTRY_COMPARE_WITH_TIMEOUT(waveform->snapshot()->range, local, 3000);
        QVERIFY(!waveform->snapshot()->complete);
        QPushButton *exact = nullptr;
        for (auto *button : window.findChildren<QPushButton *>())
            if (button->text() == "Exact Waveform")
                exact = button;
        QVERIFY(exact);
        exact->click();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && waveform->snapshot()->complete, 3000);
        QCOMPARE(waveform->snapshot()->range, local);
        QCOMPARE(waterfall->viewport(), fullRange);

        // Waterfall navigation resets independent zoom and rejects queued local data.
        waveform->setViewport({2000, 2032});
        waveform->setViewport({3000, 3064});
        const rf::FrameRange next{10000, 11024};
        waterfall->setViewport(next);
        QCOMPARE(waveform->viewport(), next);
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot() && waveform->snapshot()->range == next, 3000);
        QCOMPARE(window.selectedRange(), analysisRange);
    }
    void waveformFollowsWaterfallViewport()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("levels.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(QByteArray::fromHex("002000f0").repeated(262144)), qint64{1048576});
        QCOMPARE(file.write(QByteArray::fromHex("006000d0").repeated(262144)), qint64{1048576});
        file.close();
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::RecordingDescriptor descriptor;
        descriptor.path = file.fileName();
        rf::MainWindow window(nullptr, preferences);
        window.findChild<QDockWidget *>("waveformDock")->show();
        window.show();
        QTest::mouseMove(&window, QPoint(5, 5));
        window.openRecording(descriptor, {0, 262144});
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *waveform = window.findChild<rf::WaveformPlot *>("waveformPlot");
        auto *minimap = window.findChild<rf::WaterfallMinimap *>("waterfallMinimap");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && waveform->snapshot(), 10000);
        QCOMPARE(waveform->snapshot()->range, waterfall->viewport());

        const rf::FrameRange entire{0, 524288};
        minimap->viewportChanged(entire);
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot() && waveform->snapshot()->range == entire,
                                10000);
        QVERIFY(!waveform->snapshot()->complete);
        QCOMPARE(waveform->snapshot()->points.front().minI, 0.25);
        QCOMPARE(waveform->snapshot()->points.back().maxI, 0.75);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/waveform-full.png"));
        }
        const auto fullWaveform = waveform->snapshot();
        const auto displayed = waterfall->snapshot();
        waterfall->frameHovered(displayed->rowStarts.back());
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart,
                                  displayed->rowStarts.back(), 10000);
        QCOMPARE(waveform->snapshot(), fullWaveform);

        const rf::FrameRange chunk{300000, 304096};
        waterfall->setViewport(chunk);
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot() && waveform->snapshot()->range == chunk,
                                10000);
        QVERIFY(waveform->snapshot()->complete);
        QCOMPARE(waveform->snapshot()->points.front().minI, 0.75);
        QCOMPARE(waveform->snapshot()->points.back().minQ, -0.375);
        QCOMPARE(window.selectedRange(), (rf::FrameRange{0, 262144}));
        if (!screenshots.isEmpty())
            QVERIFY(window.grab().save(screenshots + "/waveform-chunk.png"));

        // Rapid navigation must display only the last requested time interval.
        waterfall->setViewport({1024, 5120});
        waterfall->setViewport({400000, 404096});
        waterfall->setViewport({2048, 6144});
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot() &&
                                    waveform->snapshot()->range == (rf::FrameRange{2048, 6144}),
                                10000);
        QCOMPARE(waveform->snapshot()->points.front().maxI, 0.25);
        QCOMPARE(waveform->snapshot()->points.back().maxQ, -0.125);

        const auto beforeZoom = waterfall->viewport();
        const QPoint center(200, waterfall->height() / 2);
        QWheelEvent timeZoom(center, waterfall->mapToGlobal(center), {}, QPoint(0, 120),
                             Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(waterfall, &timeZoom);
        QVERIFY(waterfall->viewport().size() < beforeZoom.size());
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot() &&
                                    waveform->snapshot()->range == waterfall->viewport(), 10000);
        const auto beforePan = waterfall->viewport();
        QTest::mousePress(waterfall, Qt::LeftButton, Qt::ControlModifier, center);
        moveMouse(waterfall, center + QPoint(0, -40), Qt::LeftButton, Qt::ControlModifier);
        QTest::mouseRelease(waterfall, Qt::LeftButton, Qt::ControlModifier, center + QPoint(0, -40));
        QVERIFY(waterfall->viewport() != beforePan);
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot() &&
                                    waveform->snapshot()->range == waterfall->viewport(), 10000);

        // Exact waveform uses the visible interval, independently of analysis fields.
        const rf::FrameRange largeChunk{270000, 470000};
        waterfall->setViewport(largeChunk);
        QTRY_VERIFY_WITH_TIMEOUT(waveform->snapshot() && waveform->snapshot()->range == largeChunk,
                                10000);
        QVERIFY(!waveform->snapshot()->complete);
        auto *exact = findAction(window, "Exact Waveform");
        QVERIFY(exact);
        exact->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && waveform->snapshot()->complete, 10000);
        QCOMPARE(waveform->snapshot()->range, largeChunk);
        const auto exactWaveform = waveform->snapshot();
        const auto [left, right] = waterfall->frequencyRange();
        waterfall->setFrequencyRange(left / 2, right / 2);
        QTRY_VERIFY_WITH_TIMEOUT(waterfall->snapshot()->waterfallBand &&
                                    waterfall->snapshot()->waterfallBand->first >= left / 2,
                                10000);
        QCOMPARE(waveform->snapshot(), exactWaveform);

        // An exact result queued before navigation must not replace the new interval.
        exact->trigger();
        waterfall->setViewport({1024, 5120});
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && waveform->snapshot() &&
                                    waveform->snapshot()->range == (rf::FrameRange{1024, 5120}),
                                10000);
        QCOMPARE(waveform->snapshot()->points.front().minI, 0.25);
    }
    void sharedFrameBeyondWaveformPreview()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("long.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(200000 * 4));
        file.close();
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::RecordingDescriptor descriptor;
        descriptor.path = file.fileName();
        rf::MainWindow window(nullptr, preferences);
        window.findChild<QDockWidget *>("waveformDock")->show();
        window.show();
        QTest::mouseMove(&window, QPoint(5, 5));
        window.openRecording(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *waveform = window.findChild<rf::WaveformPlot *>("waveformPlot");
        const auto preview = window.previewResult();
        const auto lastFrame = preview->rowStarts.back();
        QCOMPARE(preview->waveform.range, waterfall->viewport());
        QVERIFY(lastFrame >= std::uint64_t{131072});
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier,
                          rowPosition(*waterfall, preview->rowStarts.size() - 1,
                                      preview->rowStarts.size()));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, lastFrame, 10000);
        QSignalSpy hovered(waveform, &rf::WaveformPlot::frameHovered);
        QSignalSpy cursor(waveform, &rf::WaveformPlot::cursorChanged);
        QTest::mouseMove(waveform, QPoint(76, 60));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{0});
        QVERIFY(cursor.last().at(0).toString().contains("click to unfreeze"));
        auto *exact = findAction(window, "Exact Waveform");
        QVERIFY(exact);
        exact->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy(), 10000);
        QTest::mouseMove(waveform, QPoint(77, 60));
        QTest::mouseMove(waveform, QPoint(76, 60));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{0});
        QCOMPARE(window.spectrumResult()->spectrumStart, lastFrame); // Remains frozen.
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier,
                          rowPosition(*waterfall, 0, preview->rowStarts.size()));
        QTest::mouseMove(waterfall, rowPosition(*waterfall, preview->rowStarts.size() - 1,
                                              preview->rowStarts.size()));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, lastFrame, 10000);
        QTest::mouseMove(waveform, QPoint(77, 60));
        QTest::mouseMove(waveform, QPoint(76, 60));
        QCOMPARE(hovered.last().at(0).toULongLong(), std::uint64_t{0});
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
    }
    void waterfallHoverBand_data()
    {
        QTest::addColumn<int>("row");
        QTest::newRow("first") << 0;
        QTest::newRow("middle") << 1;
        QTest::newRow("last") << 2;
    }
    void waterfallHoverBand()
    {
        QFETCH(int, row);
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        plot.show();
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {0, 1280};
        result->frequencies = {-1, 0, 1};
        result->columns = 3;
        result->rowStarts = {0, 256, 1024};
        result->waterfall.assign(9, 0.01);
        plot.setPreview(result, 256);
        QTest::mouseMove(&plot, QPoint(10, 10));
        const auto original = plot.grab().toImage();
        QSignalSpy hovered(&plot, &rf::WaterfallPlot::frameHovered);
        QTest::mouseMove(&plot, rowPosition(plot, row, 3));
        QCOMPARE(hovered.last().at(0).toULongLong(), result->rowStarts[row]);
        const auto highlighted = plot.grab().toImage();
        for (int y = 32; y < 272; ++y)
            QCOMPARE(highlighted.pixelColor(200, y) != original.pixelColor(200, y),
                     y >= 32 + row * 80 && y < 32 + (row + 1) * 80);
        QTest::mouseMove(&plot, QPoint(10, 10));
        QCOMPARE(plot.grab().toImage(), original);
        QTest::mouseMove(&plot, rowPosition(plot, row, 3));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&plot, &leave);
        QCOMPARE(plot.grab().toImage(), original);
        QTest::mouseMove(&plot, QPoint(101, 32 + row * 80));
        QCOMPARE(hovered.last().at(0).toULongLong(), result->rowStarts[row]);
        plot.setPreview(result, 256);
        QCOMPARE(plot.grab().toImage(), original);
    }
    void waterfallLivePanImage_data()
    {
        QTest::addColumn<quint64>("begin");
        QTest::newRow("small-indices") << quint64{100};
        QTest::newRow("beyond-2-to-53") << quint64{9'007'199'254'740'993};
    }
    void waterfallLivePanImage()
    {
        QFETCH(quint64, begin);
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {begin, begin + 800};
        result->frequencies = {-20, -10, 0, 10, 20};
        result->columns = 5;
        for (int row = 0; row < 8; ++row) {
            result->rowStarts.push_back(begin + static_cast<quint64>(row) * 100);
            for (int column = 0; column < 5; ++column)
                result->waterfall.push_back(std::pow(10.0, (-40 + row * 4 + column) / 10.0));
        }
        plot.setPreview(result, 100);
        rf::ViewSettings view;
        view.autoRange = false;
        view.colorMin = -40;
        view.colorMax = 0;
        view.palette = "Grayscale";
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        plot.setFrameCursor(std::nullopt, true);
        plot.setTimeSelectionPanEnabled(true);
        plot.show();
        connect(&plot, &rf::WaterfallPlot::timeSelectionPanChanged, &plot,
                [&plot, begin](double fraction) {
                    const auto start = begin + static_cast<quint64>(std::llround(fraction * 800));
                    plot.setTimeSelectionRange({start, start + 800});
                });
        QSignalSpy active(&plot, &rf::WaterfallPlot::timeSelectionPanActiveChanged);
        QSignalSpy pans(&plot, &rf::WaterfallPlot::timeSelectionPanChanged);
        QSignalSpy clicked(&plot, &rf::WaterfallPlot::frameClicked);
        QSignalSpy frequencies(&plot, &rf::WaterfallPlot::frequencyRangeChanged);
        const QPoint center(326, 152);
        QCOMPARE(plot.grab().toImage().pixelColor(326, 33), QColor(13, 13, 13));
        QTest::mousePress(&plot, Qt::LeftButton, Qt::ControlModifier, center);
        moveMouse(&plot, center - QPoint(0, 60), Qt::LeftButton);
        QCOMPARE(pans.last().at(0).toDouble(), 0.25);
        const auto moved = plot.grab().toImage();
        QCOMPARE(moved.pixelColor(326, 33), QColor(64, 64, 64)); // Existing rows move immediately.
        QCOMPARE(moved.pixelColor(326, 230), QColor("#101923")); // Unloaded rows stay empty.
        auto next = std::make_shared<rf::PreviewResult>(*result);
        next->range = {begin + 100, begin + 900}; // A completed preview can trail the pointer.
        next->rowStarts.clear();
        next->waterfall.clear();
        for (int row = 0; row < 16; ++row) {
            next->rowStarts.push_back(begin + 100 + static_cast<quint64>(row) * 50);
            for (int column = 0; column < 5; ++column)
                next->waterfall.push_back(std::pow(10.0, (-36 + row * 2 + column) / 10.0));
        }
        plot.setPreview(next, 100, false);
        QCOMPARE(plot.cursor().shape(), Qt::ClosedHandCursor);
        QCOMPARE(plot.grab().toImage().pixelColor(326, 33), QColor(64, 64, 64));
        QVERIFY(plot.grab().toImage().pixelColor(326, 230) != QColor("#101923"));
        moveMouse(&plot, center - QPoint(0, 120), Qt::LeftButton);
        QCOMPARE(pans.last().at(0).toDouble(), 0.5); // Original anchor survives changed row counts.
        QCOMPARE(plot.grab().toImage().pixelColor(326, 33), QColor(115, 115, 115));
        QCOMPARE(active.count(), 1);
        moveMouse(&plot, center, Qt::LeftButton);
        QCOMPARE(pans.last().at(0).toDouble(), 0.0);
        QCOMPARE(plot.grab().toImage().pixelColor(326, 33), QColor("#101923"));
        QCOMPARE(plot.grab().toImage().pixelColor(326, 80), QColor(51, 51, 51));
        QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, center);
        QCOMPARE(active.count(), 2);
        QCOMPARE(clicked.count(), 0);
        QCOMPARE(frequencies.count(), 0);
    }
    void waterfallViewportPan_data()
    {
        QTest::addColumn<quint64>("length");
        QTest::newRow("slice") << quint64{2048};
        QTest::newRow("one-fft-window") << quint64{256};
    }
    void waterfallViewportPan()
    {
        QFETCH(quint64, length);
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        window.openRecording(toneRecording(directory.filePath("tones.iq"), std::vector<int>(32, 8)));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *start = window.findChild<QLineEdit *>("selectionStart");
        auto *end = window.findChild<QLineEdit *>("selectionEnd");
        start->setText("1024");
        end->setText(QString::number(1024 + length));
        QTest::mouseClick(window.findChild<QPushButton *>("applySelection"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *spectrum = window.findChild<rf::SpectrumPlot *>("spectrumPlot");
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        QSignalSpy frequencies(spectrum, &rf::SpectrumPlot::frequencyRangeChanged);
        const QPoint zoomPosition(200, 60);
        QWheelEvent zoom(zoomPosition, spectrum->mapToGlobal(zoomPosition), {}, QPoint(0, 120),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(spectrum, &zoom);
        QCOMPARE(frequencies.count(), 1);
        const auto frequencyLeft = frequencies.last().at(0).toDouble();
        frequencies.clear();
        const auto preview = window.previewResult();
        const int height = waterfall->height() - 70;
        const QPoint center(150, 32 + height / 2);
        const auto analysisRange = window.selectedRange();
        QSignalSpy views(waterfall, &rf::WaterfallPlot::viewportChanged);
        QTest::mousePress(waterfall, Qt::LeftButton, Qt::ControlModifier, center);
        for (const int offset : {-height / 4, -height / 2}) {
            moveMouse(waterfall, center + QPoint(80, offset), Qt::LeftButton);
            const auto begin = 1024 + static_cast<quint64>(std::llround(-double(offset) / height * length));
            QCOMPARE(waterfall->viewport(), (rf::FrameRange{begin, begin + length}));
            QCOMPARE(window.selectedRange(), analysisRange);
            QCOMPARE(start->text(), QString::number(analysisRange.begin));
            QCOMPARE(end->text(), QString::number(analysisRange.end));
            QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult() &&
                                        waterfall->snapshot()->range == waterfall->viewport(), 3000);
            QVERIFY(!views.empty());
            QCOMPARE(frequencies.count(), 0);
        }
        QCOMPARE(window.previewResult(), preview);
        const auto selected = window.selectedRange();
        QTest::mouseRelease(waterfall, Qt::LeftButton, Qt::NoModifier,
                            center + QPoint(80, -height / 2));
        QVERIFY(!views.empty());
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(window.previewResult()->range, selected);
        QCOMPARE(window.spectrumResult()->spectrumStart, selected.begin);
        QCOMPARE(frequencies.count(), 0);
        QSignalSpy cursor(spectrum, &rf::SpectrumPlot::cursorChanged);
        moveMouse(spectrum, QPoint(76, 60));
        QVERIFY(cursor.last().at(0).toString().contains(
            "Cursor: " + QString::number(std::round(frequencyLeft), 'f', 0) + " Hz"));
        for (const int offset : {height * 40, -height * 40}) {
            QTest::mousePress(waterfall, Qt::LeftButton, Qt::ControlModifier, center);
            moveMouse(waterfall, center + QPoint(80, offset), Qt::LeftButton, Qt::ControlModifier);
            const auto begin = offset > 0 ? quint64{0} : quint64{8192} - length;
            QCOMPARE(waterfall->viewport(), (rf::FrameRange{begin, begin + length}));
            QCOMPARE(window.selectedRange(), analysisRange);
            QCOMPARE(start->text(), QString::number(analysisRange.begin));
            QCOMPARE(end->text(), QString::number(analysisRange.end));
            QTest::mouseRelease(waterfall, Qt::LeftButton, Qt::ControlModifier,
                                center + QPoint(80, offset));
            QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
            QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->range, waterfall->viewport(), 5000);
        }
        const auto lastPreview = window.previewResult();
        QTest::mousePress(waterfall, Qt::LeftButton, Qt::ControlModifier, center);
        moveMouse(waterfall, center + QPoint(80, 0), Qt::LeftButton, Qt::ControlModifier);
        QTest::mouseRelease(waterfall, Qt::LeftButton, Qt::ControlModifier, center + QPoint(80, 0));
        QVERIFY(!window.isBusy());
        QCOMPARE(window.previewResult(), lastPreview);
        QCOMPARE(frequencies.count(), 0);
        QCOMPARE(errors.count(), 0);
    }
    void waterfallNavigationSynchronization_data()
    {
        QTest::addColumn<bool>("timeOnly");
        QTest::newRow("both-axes") << false;
        QTest::newRow("time-only") << true;
    }
    void waterfallNavigationSynchronization()
    {
        QFETCH(bool, timeOnly);
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {8, 16, 32, 64}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        auto *averageDock = window.findChild<QDockWidget *>("averageDock");
        QVERIFY(averageDock);
        findAction(window, "Average analysis interval")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && averageDock->isVisible(), 10000);
        QCOMPARE(errors.count(), 0);
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *spectrum = window.findChild<rf::SpectrumPlot *>("spectrumPlot");
        auto *average = averageDock->findChild<rf::SpectrumPlot *>();
        QVERIFY(waterfall && spectrum && average);
        QTest::mouseClick(waterfall, Qt::LeftButton, Qt::NoModifier, rowPosition(*waterfall, 0, 4));
        const auto preview = window.previewResult();
        const auto frame = window.spectrumResult()->spectrumStart;
        QSignalSpy ranges(waterfall, &rf::WaterfallPlot::frequencyRangeChanged);
        const QPoint center(76 + (waterfall->width() - 100) / 2,
                            32 + (waterfall->height() - 70) / 2);
        QWheelEvent event(center, waterfall->mapToGlobal(center), {}, QPoint(0, 120),
                          Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        const auto viewportBeforeZoom = waterfall->viewport();
        QApplication::sendEvent(waterfall, &event);
        QCOMPARE(waterfall->viewport(), viewportBeforeZoom);
        QCOMPARE(ranges.count(), 1);
        const auto frequencyBeforeTimeZoom = waterfall->frequencyRange();
        QWheelEvent timeZoom(center, waterfall->mapToGlobal(center), {}, QPoint(0, 120),
                             Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(waterfall, &timeZoom);
        QVERIFY(waterfall->viewport().size() < viewportBeforeZoom.size());
        QCOMPARE(waterfall->frequencyRange(), frequencyBeforeTimeZoom);
        QCOMPARE(ranges.count(), 1);
        const auto rangeCount = ranges.count();
        QTest::mousePress(waterfall, Qt::LeftButton,
                          timeOnly ? Qt::ControlModifier : Qt::NoModifier, center);
        moveMouse(waterfall, center + QPoint(40, 20), Qt::LeftButton);
        QTest::mouseRelease(waterfall, Qt::LeftButton, Qt::NoModifier, center + QPoint(40, 20));
        if (timeOnly)
            QCOMPARE(ranges.count(), rangeCount);
        else
            QVERIFY(ranges.count() > rangeCount);
        const auto left = ranges.last().at(0).toDouble();
        for (auto *plot : {spectrum, average}) {
            QSignalSpy cursor(plot, &rf::SpectrumPlot::cursorChanged);
            moveMouse(plot, QPoint(76, 60));
            QVERIFY(!cursor.isEmpty());
            QVERIFY(cursor.last().at(0).toString().contains(
                "Cursor: " + QString::number(std::round(left), 'f', 0) + " Hz"));
        }
        QCOMPARE(window.spectrumResult()->spectrumStart, frame); // Drag preserves frame freeze.
        QCOMPARE(window.previewResult(), preview);
        QCOMPARE(window.selectedRange(), preview->range);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/waterfall-navigation.png"));
        }
    }
    void waterfallSpectrumSynchronization()
    {
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        saved.view.absoluteFrequency = true;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        auto descriptor = toneRecording(directory.filePath("tones.iq"), {8, 32, 64});
        descriptor.captures = {{0, 1000, {}}, {256, {}, {}}, {512, 2000, {}}};
        rf::MainWindow window(nullptr, preferences);
        window.show();
        QTest::mouseMove(&window, QPoint(5, 5));
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        window.openRecording(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        const auto waterfall = window.previewResult();
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
        const auto peakFrequency = [&window] {
            const auto result = window.spectrumResult();
            const auto peak = std::max_element(result->spectrum.power.begin(),
                                               result->spectrum.power.end());
            return result->frequencies[peak - result->spectrum.power.begin()];
        };
        QCOMPARE(peakFrequency(), 8.0);
        auto *plot = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *spectrum = window.findChild<rf::SpectrumPlot *>("spectrumPlot");
        QSignalSpy ranges(spectrum, &rf::SpectrumPlot::frequencyRangeChanged);
        const QPointF zoomPosition(200, 60);
        QWheelEvent zoom(zoomPosition, spectrum->mapToGlobal(zoomPosition.toPoint()), {},
                         QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(spectrum, &zoom);
        QCOMPARE(ranges.count(), 1);
        QSignalSpy cursor(spectrum, &rf::SpectrumPlot::cursorChanged);
        const auto checkCursor = [&](double center) {
            QTest::mouseMove(spectrum, QPoint(76, 60));
            const auto &frequencies = window.spectrumResult()->frequencies;
            const double left = ranges.first().at(0).toDouble();
            const double expected = *std::lower_bound(frequencies.begin(), frequencies.end(), left) +
                                    center;
            return !cursor.isEmpty() && cursor.last().at(0).toString().contains(
                                           QString::number(expected, 'g', 17) + " Hz");
        };
        for (const auto row : {1, 2, 0}) {
            QTest::mouseMove(plot, rowPosition(*plot, row, 3));
            QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart,
                                      static_cast<std::uint64_t>(row * 256), 10000);
            QCOMPARE(peakFrequency(), row == 0 ? 8.0 : row == 1 ? 32.0 : 64.0);
            QVERIFY(checkCursor(row == 0 ? 1000 : row == 1 ? 0 : 2000));
            QCOMPARE(window.previewResult(), waterfall);
            QCOMPARE(window.selectedRange(), waterfall->range);
            QCOMPARE(ranges.count(), 1);
        }
        // Deliver rapid moves without servicing worker results between them.
        const auto move = [plot](int row) {
            const QPointF position = rowPosition(*plot, row, 3);
            QMouseEvent event(QEvent::MouseMove, position,
                              plot->mapToGlobal(position.toPoint()), Qt::NoButton, Qt::NoButton,
                              Qt::NoModifier);
            QApplication::sendEvent(plot, &event);
        };
        for (const auto row : {2, 1, 0, 1, 2})
            move(row);
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{512},
                                  10000);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(plot, &leave);
        QTest::qWait(50);
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{512});
        QCOMPARE(peakFrequency(), 64.0);
        move(0);
        auto *average = findAction(window, "Average analysis interval");
        QVERIFY(average);
        average->trigger();
        QVERIFY(window.isBusy());
        move(2);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() &&
                                    window.spectrumResult()->spectrumStart == 512,
                                10000);
        auto *averageDock = window.findChild<QDockWidget *>("averageDock");
        QVERIFY(averageDock->findChild<QLabel *>()->text().contains("Complete pass"));
        move(1);
        window.findChild<QLineEdit *>("selectionStart")->setText("256");
        window.findChild<QLineEdit *>("selectionEnd")->setText("768");
        QTest::mouseClick(window.findChild<QPushButton *>("applySelection"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{256});
        QTest::qWait(50);
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{256});
        auto *fft = window.findChild<QComboBox *>("fftSize");
        fft->setCurrentIndex(fft->findData(512));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        QCOMPARE(window.spectrumResult()->spectrum.power.size(), std::size_t{0});
        QVERIFY(!window.spectrumResult()->spectrum.valid); // This window crosses the retune.
        window.openRecording(toneRecording(directory.filePath("new.iq"), {64, 32, 8}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
        QCOMPARE(errors.count(), 0);
    }
    void waterfallOverviewAndInvalidFrames()
    {
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        std::vector<int> bins(160, 8);
        bins[158] = bins[159] = 64;
        auto descriptor = toneRecording(directory.filePath("overview.iq"), bins);
        descriptor.captures = {{0, {}, {}}, {128, {}, {}}, {256, {}, {}}};
        rf::MainWindow window(nullptr, preferences);
        window.show();
        QTest::mouseMove(&window, QPoint(5, 5));
        window.openRecording(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        QVERIFY(window.previewResult()->sampled);
        QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
        QVERIFY(!window.spectrumResult()->spectrum.valid);
        auto *plot = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *overview = findAction(window, "Exact waterfall overview + average");
        QVERIFY(overview);
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 1) {
                overview->trigger();
                QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
                QVERIFY(window.previewResult()->aggregated);
                QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
            }
            const auto preview = window.previewResult();
            const auto displayed = plot->snapshot();
            QTest::mouseMove(plot, rowPosition(*plot, displayed->rowStarts.size() - 1,
                                              displayed->rowStarts.size()));
            QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart,
                                      displayed->rowStarts.back(), 10000);
            const auto result = window.spectrumResult();
            QVERIFY(result->spectrum.valid);
            const auto peak = std::max_element(result->spectrum.power.begin(),
                                               result->spectrum.power.end());
            QCOMPARE(result->frequencies[peak - result->spectrum.power.begin()], 64.0);
            QCOMPARE(window.previewResult(), preview);
            const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
            if (!screenshots.isEmpty() && pass == 0) {
                QVERIFY(QDir().mkpath(screenshots));
                QVERIFY(window.grab().save(screenshots + "/waterfall-hover.png"));
            }
            QTest::mouseMove(plot, rowPosition(*plot, 0, preview->rowStarts.size()));
            QCOMPARE(window.spectrumResult()->spectrumStart, std::uint64_t{0});
            QVERIFY(!window.spectrumResult()->spectrum.valid);
            QVERIFY(window.spectrumResult()->spectrum.power.empty());
        }
    }
    void waterfallSpectrumExports()
    {
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        QTest::mouseMove(&window, QPoint(5, 5));
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {8, 32, 64}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        auto *plot = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        QTest::mouseMove(plot, rowPosition(*plot, 2, 3));
        QTRY_COMPARE_WITH_TIMEOUT(window.spectrumResult()->spectrumStart, std::uint64_t{512},
                                  10000);
        const auto selected = window.spectrumResult();
        auto *spectrum = window.findChild<rf::SpectrumPlot *>("spectrumPlot");
        const auto selectBand = [&](int first, int last) {
            const auto point = [&](int bin) {
                return QPoint(76 + qRound(bin * (spectrum->width() - 100) / 255.0), 70);
            };
            QTest::mouseClick(spectrum, Qt::LeftButton, Qt::ShiftModifier, point(first));
            QTest::mouseClick(spectrum, Qt::LeftButton, Qt::NoModifier, point(last));
        };
        selectBand(185, 201);
        spectrum->findChild<QAction *>("setSignalBand")->trigger();
        selectBand(40, 70);
        spectrum->findChild<QAction *>("setNoiseBand")->trigger();
        const auto exportedBands = spectrum->bandMeasurements();
        QVERIFY(exportedBands["selected"].toObject()["occupied_bandwidth"].toObject()
                    ["available"].toBool());
        QVERIFY(exportedBands["snr"].toObject()["available"].toBool());
        const auto nativeDialogs = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restoreDialogs = qScopeGuard([nativeDialogs] {
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogs);
        });
        const auto csvPath = directory.filePath("spectrum.csv");
        bool csvDialogHandled = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QFileDialog *>();
            if (!dialog)
                return;
            dialog->selectFile(csvPath);
            csvDialogHandled = true;
            static_cast<QDialog *>(dialog)->accept();
        });
        auto *csv = findAction(window, "Export current spectrum CSV…");
        QVERIFY(csv);
        csv->trigger();
        QVERIFY(csvDialogHandled);
        // A new hover must not cancel the export or change its captured bins.
        const QPointF position = rowPosition(*plot, 1, 3);
        QMouseEvent move(QEvent::MouseMove, position, plot->mapToGlobal(position.toPoint()),
                         Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(plot, &move);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && QFileInfo::exists(csvPath) &&
                                    window.spectrumResult()->spectrumStart == 256,
                                10000);
        QFile file(csvPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto metadata = QJsonDocument::fromJson(file.readLine().mid(2)).object();
        QCOMPARE(metadata["start"].toString(), QString("512"));
        QCOMPARE(metadata["end"].toString(), QString("768"));
        QCOMPARE(metadata["band_measurements"].toObject(), exportedBands);
        QCOMPARE(metadata["fft_size"].toInt(), 256);
        QCOMPARE(metadata["unit"].toString(), QString("dBFS"));
        QCOMPARE(metadata["coverage"].toObject()["enbw_hz"].toDouble(),
                 selected->spectrum.enbwHz);
        file.readLine(); // Column headings.
        for (std::size_t bin = 0; bin < selected->spectrum.power.size(); ++bin) {
            const auto values = file.readLine().trimmed().split(',');
            QCOMPARE(values.size(), 3);
            QCOMPARE(values[0].toDouble(), selected->frequencies[bin]);
            QCOMPARE(values[1].toDouble(), selected->spectrum.power[bin]);
        }
        QVERIFY(file.atEnd());
        const auto pngPath = directory.filePath("spectrum.png");
        const auto pngBands = spectrum->bandMeasurements();
        bool pngDialogHandled = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QInputDialog *>();
            if (!dialog)
                return;
            dialog->setTextValue("Spectrum");
            QTimer::singleShot(0, &window, [&] {
                auto *fileDialog = window.findChild<QFileDialog *>();
                if (!fileDialog)
                    return;
                fileDialog->selectFile(pngPath);
                pngDialogHandled = true;
                static_cast<QDialog *>(fileDialog)->accept();
            });
            dialog->accept();
        });
        auto *png = findAction(window, "Export plot PNG…");
        QVERIFY(png);
        png->trigger();
        QVERIFY(pngDialogHandled);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && QFileInfo::exists(pngPath), 10000);
        const QImage image(pngPath);
        QVERIFY(!image.isNull());
        const auto pngMetadata =
            QJsonDocument::fromJson(image.text("CroccoSpectrum").toUtf8()).object();
        QCOMPARE(pngMetadata["start"].toString(), QString("256"));
        QCOMPARE(pngMetadata["end"].toString(), QString("512"));
        QCOMPARE(pngMetadata["band_measurements"].toObject(), pngBands);
        QCOMPARE(pngMetadata["dsp"].toObject(), rf::dspToJson(saved.dsp));
        QVERIFY(!pngMetadata["sampled_preview"].toBool());
        QVERIFY(!pngMetadata["exact_overview"].toBool());
        window.findChild<QPushButton *>("averageSelection")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy(), 10000);
        spectrum = window.findChild<QDockWidget *>("averageDock")->findChild<rf::SpectrumPlot *>();
        QVERIFY(spectrum);
        selectBand(185, 201);
        spectrum->findChild<QAction *>("setSignalBand")->trigger();
        selectBand(40, 70);
        spectrum->findChild<QAction *>("setNoiseBand")->trigger();
        const auto averageBands = spectrum->bandMeasurements();
        QVERIFY(averageBands["selected"].toObject()["occupied_bandwidth"].toObject()
                    ["available"].toBool());
        QVERIFY(averageBands["snr"].toObject()["available"].toBool());
        const auto averageCsvPath = directory.filePath("average.csv");
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QFileDialog *>();
            if (dialog) {
                dialog->selectFile(averageCsvPath);
                static_cast<QDialog *>(dialog)->accept();
            }
        });
        findAction(window, "Export average / max-hold CSV…")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && QFileInfo::exists(averageCsvPath), 10000);
        QFile averageFile(averageCsvPath);
        QVERIFY(averageFile.open(QIODevice::ReadOnly));
        const auto averageMetadata =
            QJsonDocument::fromJson(averageFile.readLine().mid(2)).object();
        QCOMPARE(averageMetadata["band_measurements"].toObject(), averageBands);
        QCOMPARE(averageMetadata["start"].toString(), QString("0"));
        QCOMPARE(averageMetadata["end"].toString(), QString("768"));
        QCOMPARE(averageMetadata["method"].toString(), QString("linear_power_mean"));
        const auto averagePngPath = directory.filePath("average.png");
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QInputDialog *>();
            if (!dialog)
                return;
            dialog->setTextValue("Average spectrum");
            QTimer::singleShot(0, &window, [&] {
                auto *fileDialog = window.findChild<QFileDialog *>();
                if (fileDialog) {
                    fileDialog->selectFile(averagePngPath);
                    static_cast<QDialog *>(fileDialog)->accept();
                }
            });
            dialog->accept();
        });
        png->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && QFileInfo::exists(averagePngPath), 10000);
        const auto averagePngMetadata = QJsonDocument::fromJson(
            QImage(averagePngPath).text("CroccoSpectrum").toUtf8()).object();
        QCOMPARE(averagePngMetadata["band_measurements"].toObject(), averageBands);
        QCOMPARE(averagePngMetadata["start"].toString(), QString("0"));
        QCOMPARE(averagePngMetadata["end"].toString(), QString("768"));
        QCOMPARE(averagePngMetadata["dsp"].toObject(), rf::dspToJson(saved.dsp));
        QCOMPARE(averagePngMetadata["method"].toString(), QString("linear_power_mean"));
    }
    void brandingAndAbout()
    {
        QTemporaryDir directory;
        rf::MainWindow window(nullptr, directory.filePath("preferences.json"));
        window.show();
        QCOMPARE(window.windowTitle(), QString("CroccoSpectrum"));
        QVERIFY(!window.windowIcon().pixmap(64, 64).isNull());
        auto *about = window.findChild<QAction *>("aboutCroccoSpectrum");
        QVERIFY(about);
        bool visibleLogo = false;
        bool correctTitle = false;
        bool screenshotSaved = true;
        // The modal event loop services this timer after the dialog is painted.
        QTimer::singleShot(50, &window, [&] {
            auto *dialog = window.findChild<QDialog *>("aboutDialog");
            if (!dialog)
                return;
            correctTitle = dialog->windowTitle() == "About CroccoSpectrum";
            auto *logo = dialog->findChild<QLabel *>("aboutLogo");
            visibleLogo = logo && logo->isVisible() && !logo->pixmap().isNull();
            const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
            if (!screenshots.isEmpty())
                screenshotSaved =
                    QDir().mkpath(screenshots) && dialog->grab().save(screenshots + "/about.png");
            dialog->reject();
        });
        about->trigger();
        QVERIFY(correctTitle);
        QVERIFY(visibleLogo);
        QVERIFY(screenshotSaved);
    }
    void darkTheme()
    {
        const auto originalPalette = QApplication::palette();
        const auto restorePalette =
            qScopeGuard([&] { QApplication::setPalette(originalPalette); });
        // Simulate a dark desktop: disabling dark mode must still produce light controls.
        QApplication::setPalette(QPalette(QColor("#202b36")));
        QTemporaryDir directory;
        const auto path = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        rf::savePreferences(path, saved);
        rf::MainWindow window(nullptr, path);
        window.show();
        auto *action = window.findChild<QAction *>("darkTheme");
        QVERIFY(action);
        QVERIFY(action->isCheckable());
        QVERIFY(!action->isChecked());
        const auto lightPalette = QApplication::palette();
        QVERIFY(lightPalette.color(QPalette::Window).lightness() > 128);
        auto *shortcuts = window.findChild<QAction *>("keyboardShortcuts");
        QVERIFY(shortcuts);
        shortcuts->trigger();
        auto *dialog = window.findChild<QDialog *>("keyboardShortcutsDialog");
        QVERIFY(dialog);
        auto *panel = window.findChild<QDockWidget *>("waveformDock");
        QVERIFY(panel);
        panel->setFloating(true);
        panel->show();
        window.openRecording(toneRecording(directory.filePath("signal.iq"), {4, 4, 4, 4}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        const auto preview = window.previewResult();
        QSignalSpy displayed(&window, &rf::MainWindow::analysisDisplayed);
        action->trigger();
        QVERIFY(action->isChecked());
        const auto darkPalette = QApplication::palette();
        QVERIFY(darkPalette.color(QPalette::Window).lightness() < 128);
        QVERIFY(darkPalette.color(QPalette::Text).lightness() >
                darkPalette.color(QPalette::Base).lightness());
        QVERIFY(darkPalette.color(QPalette::Disabled, QPalette::Text).lightness() >
                darkPalette.color(QPalette::Disabled, QPalette::Base).lightness());
        const std::array<QWidget *, 5> widgets{
            window.menuBar(), window.findChild<QLineEdit *>("selectionStart"),
            window.findChild<QComboBox *>("fftSize"), dialog, panel};
        for (auto *widget : widgets) {
            QVERIFY(widget);
            QTRY_COMPARE(widget->palette().color(QPalette::Window),
                         darkPalette.color(QPalette::Window));
            QCOMPARE(widget->palette().color(QPalette::Text), darkPalette.color(QPalette::Text));
        }
        QVERIFY(rf::readPreferences(path).darkTheme);
        dialog->close();
        panel->setFloating(false);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/dark-theme.png"));
        }
        window.close();
        rf::MainWindow restored(nullptr, path);
        restored.show();
        auto *restoredAction = restored.findChild<QAction *>("darkTheme");
        QVERIFY(restoredAction);
        QVERIFY(restoredAction->isChecked());
        QCOMPARE(QApplication::palette(), darkPalette);
        restoredAction->trigger();
        QVERIFY(!restoredAction->isChecked());
        QCOMPARE(QApplication::palette(), lightPalette);
        QTRY_COMPARE(window.menuBar()->palette().color(QPalette::Window),
                     lightPalette.color(QPalette::Window));
        QVERIFY(!rf::readPreferences(path).darkTheme);
        if (!screenshots.isEmpty())
            QVERIFY(restored.grab().save(screenshots + "/light-theme.png"));
        restored.close();
        rf::MainWindow lightRestored(nullptr, path);
        QVERIFY(!lightRestored.findChild<QAction *>("darkTheme")->isChecked());
        QCOMPARE(QApplication::palette(), lightPalette);
        QTest::qWait(150);
        QCOMPARE(window.previewResult(), preview);
        QCOMPARE(displayed.count(), 0); // Theme changes must not recompute analysis.
    }
    void legacyPreferencesSurviveRename()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto oldConfig = qgetenv("XDG_CONFIG_HOME");
        const auto oldOrganization = QCoreApplication::organizationName();
        const auto oldApplication = QCoreApplication::applicationName();
        const auto restoreEnvironment = qScopeGuard([&] {
            if (oldConfig.isNull())
                qunsetenv("XDG_CONFIG_HOME");
            else
                qputenv("XDG_CONFIG_HOME", oldConfig);
            QCoreApplication::setOrganizationName(oldOrganization);
            QCoreApplication::setApplicationName(oldApplication);
        });
        qputenv("XDG_CONFIG_HOME", directory.path().toUtf8());
        QCoreApplication::setOrganizationName("CroccoSpectrum");
        QCoreApplication::setApplicationName("CroccoSpectrum");
        const auto legacyPath = directory.filePath("RFAnalyzer/rf-analyzer/preferences.json");
        QVERIFY(QDir().mkpath(directory.filePath("RFAnalyzer/rf-analyzer")));
        rf::Preferences saved;
        saved.dsp.fftSize = 8192;
        saved.view.colorMin = -110;
        rf::savePreferences(legacyPath, saved);
        rf::MainWindow window;
        QCOMPARE(window.dspSettings().fftSize, 8192);
        window.close();
        const auto renamedPath =
            QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) +
            "/preferences.json";
        QCOMPARE(rf::readPreferences(renamedPath).view.colorMin, -110.0);
        QCOMPARE(rf::readPreferences(legacyPath).dsp.fftSize, 8192);
    }
    void spectrumFrequencyAxisRounding_data()
    {
        QTest::addColumn<double>("span");
        QTest::addColumn<double>("center");
        QTest::addColumn<double>("roundedLeft");
        QTest::newRow("Hz") << 400.0 << 0.0 << -230.0;
        QTest::newRow("kHz") << 4000.0 << 0.0 << -2296.0;
        QTest::newRow("MHz") << 400'000.0 << 915'000'000.0 << -229'600.0;
        QTest::newRow("GHz") << 4'000'000.0 << 2'400'000'000.0 << -2'296'000.0;
        QTest::newRow("narrow-GHz") << 400.0 << 2'400'000'000.0 << -230.0;
        QTest::newRow("sub-Hz") << 0.4 << 0.0 << -0.23;
    }
    void spectrumFrequencyAxisRounding()
    {
        QFETCH(double, span);
        QFETCH(double, center);
        QFETCH(double, roundedLeft);
        for (const bool average : {false, true}) {
            rf::SpectrumPlot plot;
            plot.resize(600, 250);
            auto result = std::make_shared<rf::PreviewResult>();
            result->frequencies = {-span, 0, span};
            result->spectrum.power = {0.25, 0.5, 0.25};
            if (average) {
                auto mean = std::make_shared<rf::AverageResult>();
                mean->frequencies = result->frequencies;
                mean->averagePower = result->spectrum.power;
                mean->validWindows = 1;
                plot.setAverage(mean, false);
            } else
                plot.setPreview(result);
            rf::ViewSettings view;
            view.absoluteFrequency = center != 0;
            plot.setView(view, rf::PowerScale::Spectrum, center);
            plot.setFrequencyRange(-span / 2, span / 2);
            const QRect axis(0, plot.height() - 33, plot.width(), 18);
            const auto original = plot.grab(axis).toImage();
            QTest::mousePress(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(326, 100));
            moveMouse(&plot, QPoint(363, 100), Qt::LeftButton);
            QTest::mouseRelease(&plot, Qt::LeftButton, Qt::NoModifier, QPoint(363, 100));
            moveMouse(&plot, QPoint(10, 10));
            const auto panned = plot.grab(axis).toImage();
            if (span >= 1)
                QVERIFY(panned != original); // Retain one-Hz precision even at GHz centers.
            else
                QCOMPARE(panned, original); // Sub-Hz changes round to the same integer Hz.
            // Fractional panning coordinates render as the nearest display values.
            plot.setFrequencyRange(roundedLeft, roundedLeft + span);
            QCOMPARE(plot.grab(axis).toImage(), panned);
        }
    }
    void displayUnitFormatting()
    {
        QCOMPARE(rf::decibelText(-42.345), QString("-42.3"));
        QCOMPARE(rf::decibelText(18.76), QString("18.8"));
        QCOMPARE(rf::decibelText(-0.04), QString("0.0"));
        QCOMPARE(rf::decibelText(-std::numeric_limits<double>::infinity()), QString("−∞"));
        QCOMPARE(rf::frequencyText(-0.2), QString("0 Hz"));
        QCOMPARE(rf::frequencyText(999.4), QString("999 Hz"));
        QCOMPARE(rf::frequencyText(999.6), QString("1 kHz"));
        QCOMPARE(rf::frequencyText(1234.6), QString("1.235 kHz"));
        QCOMPARE(rf::frequencyText(-1'234'567.6), QString("-1.234568 MHz"));
        QCOMPARE(rf::frequencyText(2'400'000'000.6), QString("2.400000001 GHz"));
        QCOMPARE(rf::frequencyNumber(2'400'000'000.6, 1e9), QString("2.400000001"));
        QCOMPARE(rf::durationText(0), QString("0 s"));
        QCOMPARE(rf::durationText(1.25), QString("1.25 s"));
        QCOMPARE(rf::durationText(1e-3), QString("1 ms"));
        QCOMPARE(rf::durationText(1e-6), QString("1 µs"));
        QCOMPARE(rf::durationText(1e-9), QString("1 ns"));
        QCOMPARE(rf::durationText(-2.5e-7), QString("-250 ns"));
    }
    void dynamicTimeLabels_data()
    {
        QTest::addColumn<double>("rate");
        QTest::addColumn<QString>("unit");
        QTest::newRow("seconds") << 1.0 << "s";
        QTest::newRow("milliseconds") << 1e3 << "ms";
        QTest::newRow("microseconds") << 1e6 << "µs";
        QTest::newRow("nanoseconds") << 1e9 << "ns";
    }
    void dynamicTimeLabels()
    {
        QFETCH(double, rate);
        QFETCH(QString, unit);
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {0, 4};
        result->frequencies = {-1, 0, 1};
        result->columns = 3;
        result->rowStarts = {1, 2};
        result->waterfall.assign(6, 0.25);
        plot.setPreview(result, rate);
        plot.show();
        QSignalSpy cursor(&plot, &rf::WaterfallPlot::cursorChanged);
        moveMouse(&plot, rowPosition(plot, 0, 2));
        QVERIFY(cursor.last()[0].toString().contains("· 1 " + unit + " ·"));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 0, 2));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, rowPosition(plot, 1, 2));
        QVERIFY(plot.measurementText().contains("Start: 1 " + unit));
        QVERIFY(plot.measurementText().contains("End: 2 " + unit));
        QVERIFY(plot.measurementText().contains("Duration: 1 " + unit));
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto recording = toneRecording(directory.filePath("tone.iq"), {8, 8, 8});
        recording.sampleRate = 256 * rate;
        window.openRecording(recording);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult(), 10000);
        bool resolution = false, duration = false;
        for (auto *label : window.findChildren<QLabel *>()) {
            resolution |= label->text().contains("Window: 1 " + unit + " · hop: 1 " + unit);
            duration |= label->text().contains("768 frames · 3 " + unit);
        }
        QVERIFY(resolution);
        QVERIFY(duration);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(plot.grab().save(screenshots + "/waterfall-time-" + unit + ".png"));
            QVERIFY(window.grab().save(screenshots + "/analysis-time-" + unit + ".png"));
        }
    }
    void frequencyCursorPrecision()
    {
        rf::SpectrumPlot plot;
        plot.resize(600, 250);
        plot.show();
        auto result = std::make_shared<rf::PreviewResult>();
        result->frequencies = {-95.367431640625, 0, 95.367431640625};
        result->spectrum.power = {0.25, 0.5, 0.25};
        plot.setPreview(result);
        rf::ViewSettings view;
        view.absoluteFrequency = true;
        plot.setView(view, rf::PowerScale::Spectrum, 1'000'000'000);
        QSignalSpy cursor(&plot, &rf::SpectrumPlot::cursorChanged);
        QTest::mouseMove(&plot, QPoint(76, 60));
        QTRY_VERIFY(!cursor.isEmpty());
        QVERIFY(cursor.last().at(0).toString().contains("Bin 0 · 999999905 Hz"));
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 999999905 Hz"));
        const auto badge = QRect(76, plot.height() - 37,
                                 plot.fontMetrics().horizontalAdvance("999.999905 MHz") + 12,
                                 plot.fontMetrics().height() + 2);
        const auto roundedLabel = plot.grab(badge).toImage();
        // The fractional coordinate and its nearest whole Hz render the same badge.
        plot.setView(view, rf::PowerScale::Spectrum, 1'000'000'000.367431640625);
        QCOMPARE(plot.grab(badge).toImage(), roundedLabel);
        view.absoluteFrequency = false;
        plot.setView(view, rf::PowerScale::Spectrum, 0);
        moveMouse(&plot, QPoint(76, 60));
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: -95 Hz"));
        moveMouse(&plot, QPoint(576, 60));
        QVERIFY(cursor.last().at(0).toString().contains("Cursor: 191 Hz"));
    }
    void manualDisplayRange_data()
    {
        QTest::addColumn<QString>("controlName");
        QTest::addColumn<QString>("text");
        QTest::addColumn<double>("minimum");
        QTest::addColumn<double>("maximum");
        QTest::newRow("minimum") << QString("colorMinimum") << QString("-120") << -120.0 << 0.0;
        QTest::newRow("maximum") << QString("colorMaximum") << QString("-20") << -100.0 << -20.0;
    }
    void manualDisplayRange()
    {
        QFETCH(QString, controlName);
        QFETCH(QString, text);
        QFETCH(double, minimum);
        QFETCH(double, maximum);
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.view.autoRange = true;
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto *automatic = window.findChild<QCheckBox *>("automaticRange");
        auto *adaptColors = window.findChild<QCheckBox *>("waterfallAutoRangeOnZoom");
        auto *spin = window.findChild<QDoubleSpinBox *>(controlName);
        auto *spectrum = window.findChild<rf::SpectrumPlot *>("spectrumPlot");
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        QVERIFY(automatic && adaptColors && spin && spectrum && waterfall);
        QVERIFY(automatic->isChecked()); // Restoring values must retain automatic scaling.
        window.openRecording(toneRecording(directory.filePath("tones.iq"), {8, 32, 64}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *fft = window.findChild<QComboBox *>("fftSize");
        fft->setCurrentIndex(fft->findData(512));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.spectrumResult() &&
                                    window.spectrumResult()->spectrum.power.size() == 512,
                                10000);
        QTest::qWait(150);
        QTRY_VERIFY_WITH_TIMEOUT(waterfall->snapshot() && waterfall->snapshot()->complete, 10000);
        QVERIFY(automatic->isChecked());
        const auto preview = window.previewResult();
        const auto spectrumImage = spectrum->grab().toImage();
        const auto waterfallImage = waterfall->grab().toImage();
        QSignalSpy displayed(&window, &rf::MainWindow::analysisDisplayed);
        spin->setFocus();
        spin->selectAll();
        QTest::keyClicks(spin, text);
        QTest::keyClick(spin, Qt::Key_Return);
        QCOMPARE(spin->value(), text.toDouble());
        QVERIFY(!automatic->isChecked());
        QVERIFY(!adaptColors->isEnabled());
        QVERIFY(spectrum->grab().toImage() != spectrumImage);
        QVERIFY(waterfall->grab().toImage() != waterfallImage);
        QSignalSpy cursor(spectrum, &rf::SpectrumPlot::cursorChanged);
        moveMouse(spectrum, QPoint(80, 32));
        QVERIFY(cursor.last().at(0).toString().endsWith(QString("· %1 dBFS").arg(rf::decibelText(maximum))));
        moveMouse(spectrum, QPoint(80, spectrum->height() - 38));
        QVERIFY(cursor.last().at(0).toString().endsWith(QString("· %1 dBFS").arg(rf::decibelText(minimum))));
        automatic->setChecked(true);
        QVERIFY(adaptColors->isEnabled());
        QTest::keyClick(spin, Qt::Key_Up);
        QVERIFY(!automatic->isChecked());
        QCOMPARE(spin->value(), text.toDouble() + 5);
        QTest::qWait(150);
        QCOMPARE(window.previewResult(), preview);
        QCOMPARE(displayed.count(), 0); // Display limits must not recompute analysis.
        window.close();
        const auto restored = rf::readPreferences(preferences).view;
        QVERIFY(!restored.autoRange);
        QCOMPARE(restored.colorMin, minimum + (controlName == "colorMinimum" ? 5 : 0));
        QCOMPARE(restored.colorMax, maximum + (controlName == "colorMaximum" ? 5 : 0));
    }
    void latestRequestAndPalette()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("signal.iq");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray::fromHex("00400000").repeated(50000));
        file.close();
        rf::MainWindow window(nullptr, directory.filePath("preferences.json"));
        window.show();
        QSignalSpy ready(&window, &rf::MainWindow::analysisDisplayed);
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        rf::RecordingDescriptor descriptor;
        descriptor.path = path;
        window.openRecording(descriptor);
        QTRY_VERIFY_WITH_TIMEOUT(ready.count() >= 1, 10000);
        QCOMPARE(errors.count(), 0);
        QVERIFY(window.previewResult());
        const auto before = window.previewResult();
        auto *palette = window.findChild<QComboBox *>("waterfallPalette");
        QVERIFY(palette);
        QVERIFY(palette->findText("Baudline") >= 0);
        palette->setCurrentText("Viridis");
        palette->setCurrentText("Baudline");
        window.findChild<QDoubleSpinBox *>("colorMinimum")->setValue(-80);
        auto *automaticRange = window.findChild<QCheckBox *>("automaticRange");
        auto *adaptColors = window.findChild<QCheckBox *>("waterfallAutoRangeOnZoom");
        QVERIFY(automaticRange && adaptColors);
        QVERIFY(adaptColors->isChecked());
        QVERIFY(!adaptColors->isEnabled());
        automaticRange->setChecked(true);
        QVERIFY(adaptColors->isEnabled());
        adaptColors->setChecked(false);
        QTest::qWait(250);
        QCOMPARE(window.previewResult(), before); // Palette-only editing must not run DSP.
        auto *fft = window.findChild<QComboBox *>("fftSize");
        fft->setCurrentIndex(fft->findData(512));
        fft->setCurrentIndex(fft->findData(1024));
        fft->setCurrentIndex(fft->findData(2048));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(window.dspSettings().fftSize, 2048);
        QCOMPARE(window.previewResult()->spectrum.power.size(), std::size_t{2048});
        window.findChild<QLineEdit *>("selectionStart")->setText("4096");
        window.findChild<QLineEdit *>("selectionEnd")->setText("12288");
        QTest::mouseClick(window.findChild<QPushButton *>("applySelection"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        QCOMPARE(window.selectedRange().begin, std::uint64_t{4096});
        QCOMPARE(window.previewResult()->spectrumStart, std::uint64_t{4096});
        window.close();
        const auto preferences = rf::readPreferences(directory.filePath("preferences.json"));
        QCOMPARE(preferences.dsp.fftSize, 2048);
        QCOMPARE(preferences.view.colorMin, -80.0);
        QCOMPARE(preferences.view.palette, QString("Baudline"));
        QVERIFY(!preferences.view.waterfallAutoRangeOnZoom);
        rf::MainWindow restored(nullptr, directory.filePath("preferences.json"));
        QVERIFY(!restored.findChild<QCheckBox *>("waterfallAutoRangeOnZoom")->isChecked());
        QCOMPARE(restored.findChild<QComboBox *>("waterfallPalette")->currentText(),
                 QString("Baudline"));
    }
    void waterfallRowsSettings()
    {
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.resize(1440, 980);
        window.show();
        auto *rowsMenu = window.findChild<QMenu *>("waterfallRowsMenu");
        QVERIFY(rowsMenu);
        const auto actionForRows = [rowsMenu](int rows) -> QAction * {
            for (auto *action : rowsMenu->actions())
                if (action->data().toInt() == rows)
                    return action;
            return nullptr;
        };
        QVERIFY(actionForRows(0)->isChecked());
        // Selecting a density before loading must apply to the first refinement.
        actionForRows(1024)->trigger();
        window.openRecording(toneRecording(directory.filePath("rows.iq"), std::vector<int>(4096, 12)));
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *minimap = window.findChild<rf::WaterfallMinimap *>("waterfallMinimap");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && waterfall->snapshot() &&
            waterfall->snapshot()->rowStarts.size() == 1024 && minimap->snapshot() &&
            minimap->snapshot()->complete, 10000);
        QCOMPARE(window.previewResult()->rowStarts.size(), std::size_t{128});
        const auto preview = window.previewResult();
        const auto overview = minimap->snapshot();
        const auto range = window.selectedRange();
        for (const auto rows : {128, 1024, 4096}) {
            actionForRows(rows)->trigger();
            QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->rowStarts.size(),
                                      static_cast<std::size_t>(rows), 5000);
            QCOMPARE(waterfall->viewport(), range);
            QCOMPARE(window.selectedRange(), range);
            QCOMPARE(window.previewResult(), preview);
            QCOMPARE(minimap->snapshot(), overview);
            QVERIFY(actionForRows(rows)->isChecked());
            QVERIFY(!actionForRows(0)->isChecked());
        }
        // A short viewport cannot supply more rows than complete FFT windows.
        waterfall->setViewport({256 * 512, 256 * 2560});
        QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->range, waterfall->viewport(), 5000);
        QCOMPARE(waterfall->snapshot()->rowStarts.size(), std::size_t{2048});
        actionForRows(0)->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->rowStarts.size(),
            static_cast<std::size_t>(waterfall->pixelSize().height()), 5000);
        QCOMPARE(window.selectedRange(), range);
        QCOMPARE(minimap->snapshot(), overview);
        // Explicit exact overviews use the same selected density.
        waterfall->setViewport(range);
        actionForRows(1024)->trigger();
        findAction(window, "Exact waterfall overview + average")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult()->aggregated, 10000);
        QCOMPARE(window.previewResult()->rowStarts.size(), std::size_t{1024});
        QCOMPARE(waterfall->snapshot()->rowStarts.size(), std::size_t{1024});
        window.close();
        QCOMPARE(rf::readPreferences(preferences).view.waterfallRows, 1024);
        rf::MainWindow restored(nullptr, preferences);
        auto *restoredMenu = restored.findChild<QMenu *>("waterfallRowsMenu");
        QVERIFY(restoredMenu);
        for (auto *action : restoredMenu->actions())
            QCOMPARE(action->isChecked(), action->data().toInt() == 1024);
    }
    void waterfallRowsWithLargeFft()
    {
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 65536;
        saved.dsp.overlapPercent = 0;
        saved.dsp.window = rf::Window::Rectangular;
        rf::savePreferences(preferences, saved);
        QFile file(directory.filePath("large-fft.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(1024LL * 65536 * 4));
        QVERIFY(file.seek(2LL * 65536 * 4));
        const auto burst = QByteArray::fromHex("00400000").repeated(65536);
        QCOMPARE(file.write(burst), burst.size());
        file.close();
        rf::MainWindow window(nullptr, preferences);
        window.show();
        rf::RecordingDescriptor descriptor;
        descriptor.path = file.fileName();
        window.openRecording(descriptor);
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *minimap = window.findChild<rf::WaterfallMinimap *>("waterfallMinimap");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && waterfall->snapshot() &&
            waterfall->snapshot()->rowStarts.size() == 128 && minimap->snapshot() &&
            minimap->snapshot()->complete, 30000);
        QCOMPARE(*std::max_element(waterfall->snapshot()->waterfall.begin(),
                                  waterfall->snapshot()->waterfall.end()), 0.0);
        const auto map = minimap->snapshot();
        const auto range = waterfall->viewport();
        auto *rowsMenu = window.findChild<QMenu *>("waterfallRowsMenu");
        QVERIFY(rowsMenu);
        for (const int count : {512, 1024, 128, 512}) {
            for (auto *action : rowsMenu->actions())
                if (action->data().toInt() == count)
                    action->trigger();
            QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->rowStarts.size(),
                                      static_cast<std::size_t>(count), 10000);
            QCOMPARE(waterfall->viewport(), range);
            QCOMPARE(window.selectedRange(), range);
            QCOMPARE(minimap->snapshot(), map);
            if (count > 128)
                QCOMPARE(*std::max_element(waterfall->snapshot()->waterfall.begin(),
                                          waterfall->snapshot()->waterfall.end()), 0.25);
        }
    }
    void minimapSelectorAndLargeFrameIndices()
    {
        rf::WaterfallMinimap minimap;
        minimap.resize(96, 1094);
        minimap.show();
        const std::uint64_t origin = 9007199254740993ULL;
        minimap.setRecording({origin, origin + 65536}, 256);
        minimap.setViewport({origin + 16384, origin + 32768});
        QSignalSpy changes(&minimap, &rf::WaterfallMinimap::viewportChanged);
        const auto drag = [&minimap](QPoint from, QPoint to) {
            QTest::mousePress(&minimap, Qt::LeftButton, Qt::NoModifier, from);
            moveMouse(&minimap, to, Qt::LeftButton);
            QTest::mouseRelease(&minimap, Qt::LeftButton, Qt::NoModifier, to);
        };
        drag(QPoint(48, 416), QPoint(48, 480));
        QCOMPARE(minimap.viewport(), (rf::FrameRange{origin + 20480, origin + 36864}));
        const auto end = minimap.viewport().end;
        drag(QPoint(48, qRound(minimap.selectorRect().top()) - 2), QPoint(48, 256));
        QCOMPARE(minimap.viewport().begin, origin + 14336);
        QCOMPARE(minimap.viewport().end, end);
        const auto begin = minimap.viewport().begin;
        drag(QPoint(48, qRound(minimap.selectorRect().bottom()) + 2), QPoint(48, 800));
        QCOMPARE(minimap.viewport().begin, begin);
        QCOMPARE(minimap.viewport().end, origin + 49152);
        drag(QPoint(48, qRound(minimap.selectorRect().top()) - 2), QPoint(48, 2000));
        QCOMPARE(minimap.viewport().size(), std::uint64_t{256});
        drag(QPoint(48, qRound(minimap.selectorRect().bottom()) + 2), QPoint(48, -1000));
        QCOMPARE(minimap.viewport().size(), std::uint64_t{256});
        minimap.setViewport({origin + 16384, origin + 32768});
        QTest::mouseClick(&minimap, Qt::LeftButton, Qt::NoModifier, QPoint(48, 900));
        QCOMPARE(minimap.viewport().size(), std::uint64_t{16384});
        QCOMPARE(minimap.viewport().begin, origin + 47360);
        QVERIFY(changes.count() >= 5);
    }
    void analysisIntervalFromWaterfallView()
    {
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        window.openRecording(toneRecording(directory.filePath("tones.iq"), std::vector<int>(32, 8)),
                             {0, 2048});
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *minimap = window.findChild<rf::WaterfallMinimap *>("waterfallMinimap");
        auto *useView = window.findChild<QPushButton *>("useWaterfallView");
        auto *start = window.findChild<QLineEdit *>("selectionStart");
        auto *end = window.findChild<QLineEdit *>("selectionEnd");
        QVERIFY(waterfall && minimap && useView && start && end);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult() &&
                                    minimap->snapshot() && minimap->snapshot()->complete, 10000);
        const auto overview = minimap->snapshot();
        const rf::FrameRange visible{1024, 3072};
        waterfall->setViewport(visible);
        QCOMPARE(minimap->viewport(), visible);
        QCOMPARE(window.selectedRange(), (rf::FrameRange{0, 2048}));
        QCOMPARE(start->text(), "0");
        QCOMPARE(end->text(), "2048");
        // The explicit action uses the viewport, even if draft fields were edited.
        start->setText("512");
        end->setText("1536");
        QTest::mouseClick(useView, Qt::LeftButton);
        QCOMPARE(window.selectedRange(), visible);
        QCOMPARE(start->text(), "1024");
        QCOMPARE(end->text(), "3072");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult()->range == visible,
                                10000);
        QCOMPARE(waterfall->viewport(), visible);
        QCOMPARE(minimap->snapshot(), overview);
        QTest::mouseClick(window.findChild<QPushButton *>("averageSelection"), Qt::LeftButton);
        auto *averageDock = window.findChild<QDockWidget *>("averageDock");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() &&
            averageDock->findChild<QLabel *>()->text().contains("frames [1024, 3072)"), 10000);
    }
    void seekToTimeFromMenu_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<bool>("accepted");
        QTest::addColumn<bool>("valid");
        QTest::newRow("fractional-seconds") << "5.5" << true << true;
        QTest::newRow("cancel") << "5.5" << false << true;
        QTest::newRow("negative") << "-1" << true << false;
        QTest::newRow("past-end") << "32" << true << false;
        QTest::newRow("not-a-number") << "invalid" << true << false;
    }
    void seekToTimeFromMenu()
    {
        QFETCH(QString, input);
        QFETCH(bool, accepted);
        QFETCH(bool, valid);
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        window.openRecording(toneRecording(directory.filePath("tones.iq"), std::vector<int>(32, 8)),
                             {0, 2048});
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult(), 10000);
        auto *seek = window.findChild<QAction *>("seekToTime");
        QVERIFY(seek);
        QSignalSpy errors(&window, &rf::MainWindow::analysisError);
        bool handled = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QInputDialog *>();
            if (!dialog)
                return;
            handled = true;
            dialog->setTextValue(input);
            if (accepted)
                dialog->accept();
            else
                dialog->reject();
        });
        seek->trigger();
        QVERIFY(handled);
        QCOMPARE(errors.count(), accepted && !valid ? 1 : 0);
        const rf::FrameRange expected = accepted && valid ? rf::FrameRange{1408, 3456}
                                                         : rf::FrameRange{0, 2048};
        QCOMPARE(window.selectedRange(), expected);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult()->range == expected,
                                10000);
    }
    void waterfallMinimapIntegration()
    {
        QTemporaryDir directory;
        rf::Preferences saved;
        saved.dsp.fftSize = 256;
        saved.dsp.overlapPercent = 0;
        const auto preferences = directory.filePath("preferences.json");
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.resize(1440, 980);
        window.show();
        std::vector<int> bins(1024);
        for (std::size_t row = 0; row < bins.size(); ++row)
            bins[row] = 8 + static_cast<int>((row / 16) % 96);
        window.openRecording(toneRecording(directory.filePath("tones.iq"), bins),
                             {0, 256 * 512});
        auto *minimap = window.findChild<rf::WaterfallMinimap *>("waterfallMinimap");
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        auto *start = window.findChild<QLineEdit *>("selectionStart");
        auto *end = window.findChild<QLineEdit *>("selectionEnd");
        QVERIFY(minimap && waterfall);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult() && minimap->snapshot() &&
                                minimap->snapshot()->complete && waterfall->snapshot()->rowStarts.size() > 128,
                                10000);
        const auto analysisRange = window.selectedRange();
        const auto rangeStart = start->text(), rangeEnd = end->text();
        const auto map = minimap->mapRect();
        const QPoint jump(48, qRound(map.top() + map.height() * 0.9));
        QTest::mouseClick(minimap, Qt::LeftButton, Qt::NoModifier, jump);
        QCOMPARE(waterfall->viewport(), minimap->viewport());
        QCOMPARE(waterfall->viewport().size(), analysisRange.size());
        QVERIFY(waterfall->viewport().begin > analysisRange.begin);
        QCOMPARE(window.selectedRange(), analysisRange);
        QCOMPARE(start->text(), rangeStart);
        QCOMPARE(end->text(), rangeEnd);
        QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->range, waterfall->viewport(), 5000);
        const auto box = minimap->selectorRect();
        QTest::mousePress(minimap, Qt::LeftButton, Qt::NoModifier, QPoint(48, qRound(box.top()) - 2));
        moveMouse(minimap, QPoint(48, qRound(box.top() + box.height() / 2)), Qt::LeftButton);
        QTest::mouseRelease(minimap, Qt::LeftButton, Qt::NoModifier,
                           QPoint(48, qRound(box.top() + box.height() / 2)));
        QVERIFY(waterfall->viewport().size() < analysisRange.size());
        QCOMPARE(waterfall->viewport(), minimap->viewport());
        QCOMPARE(window.selectedRange(), analysisRange);
        QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->range, waterfall->viewport(), 5000);
        moveMouse(waterfall, QPoint(100, 80));
        QTRY_VERIFY_WITH_TIMEOUT(window.spectrumResult()->spectrumStart >= waterfall->viewport().begin, 5000);
        const auto overview = minimap->snapshot();
        const auto viewBeforeWheel = waterfall->viewport();
        const QPoint center(200, waterfall->height() / 2);
        QWheelEvent wheel(center, waterfall->mapToGlobal(center), {}, QPoint(0, 120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(waterfall, &wheel);
        QVERIFY(waterfall->viewport().size() < viewBeforeWheel.size());
        QCOMPARE(minimap->viewport(), waterfall->viewport());
        QCOMPARE(minimap->snapshot(), overview); // Navigation never restarts the full scan.
        QCOMPARE(start->text(), rangeStart);
        QCOMPARE(end->text(), rangeEnd);
        QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->range, waterfall->viewport(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(waterfall->snapshot()->waterfallBand &&
            waterfall->snapshot()->waterfallBand->first <= waterfall->frequencyRange().first &&
            waterfall->snapshot()->waterfallBand->second >= waterfall->frequencyRange().second, 5000);
        auto *average = findAction(window, "Average analysis interval");
        QVERIFY(average);
        average->trigger();
        minimap->setViewport(waterfall->viewport());
        QTest::mouseClick(minimap, Qt::LeftButton, Qt::NoModifier,
                          QPoint(48, qRound(map.top() + map.height() * 0.35)));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() &&
            window.findChild<QDockWidget *>("averageDock")->isVisible(), 5000);
        QCOMPARE(window.selectedRange(), analysisRange);
        QTRY_COMPARE_WITH_TIMEOUT(waterfall->snapshot()->range, waterfall->viewport(), 5000);
        const auto viewportData = waterfall->snapshot();
        const auto viewportBounds = waterfall->viewport();
        findAction(window, "Exact waterfall overview + average")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult()->aggregated, 5000);
        QCOMPARE(waterfall->viewport(), viewportBounds);
        QCOMPARE(waterfall->snapshot(), viewportData);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.grab().save(screenshots + "/waterfall-minimap.png"));
        }
        const auto nativeDialogs = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restoreDialogs = qScopeGuard([nativeDialogs] {
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogs);
        });
        const auto path = directory.filePath("waterfall.png");
        bool handled = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QInputDialog *>();
            if (!dialog)
                return;
            dialog->setTextValue("Waterfall");
            QTimer::singleShot(0, &window, [&] {
                auto *fileDialog = window.findChild<QFileDialog *>();
                if (!fileDialog)
                    return;
                fileDialog->selectFile(path);
                handled = true;
                static_cast<QDialog *>(fileDialog)->accept();
            });
            dialog->accept();
        });
        const auto exported = waterfall->viewport();
        findAction(window, "Export plot PNG…")->trigger();
        QVERIFY(handled);
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && QFileInfo::exists(path), 5000);
        const auto metadata = QJsonDocument::fromJson(QImage(path).text("CroccoSpectrum").toUtf8()).object();
        QCOMPARE(metadata["start"].toString(), QString::number(exported.begin));
        QCOMPARE(metadata["end"].toString(), QString::number(exported.end));
        QVERIFY(exported != analysisRange);
        window.openRecording(toneRecording(directory.filePath("new.iq"), {16, 32}));
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && minimap->snapshot() &&
            minimap->snapshot()->complete && minimap->snapshot()->range.end == 512, 5000);
        QCOMPARE(minimap->viewport(), (rf::FrameRange{0, 512}));
    }
    void waterfallMeasurementSurvivesRefinement()
    {
        rf::WaterfallPlot plot;
        plot.resize(600, 310);
        plot.show();
        auto result = std::make_shared<rf::PreviewResult>();
        result->range = {0, 1024};
        result->frequencies = {-1, 0};
        result->columns = 2;
        result->rowStarts = {0, 256, 512, 768};
        result->waterfall.assign(8, 0.01);
        plot.setPreview(result, 256);
        plot.setRecordingExtent({0, 4096}, 256);
        plot.setViewport({0, 1024});
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::ShiftModifier, rowPosition(plot, 1, 4));
        QTest::mouseClick(&plot, Qt::LeftButton, Qt::NoModifier, rowPosition(plot, 3, 4));
        const auto measurement = plot.measurementRange();
        QCOMPARE(*measurement, (rf::FrameRange{256, 768}));
        auto dense = std::make_shared<rf::PreviewResult>(*result);
        dense->rowStarts = {0, 128, 256, 384, 512, 640, 768, 896};
        dense->waterfall.assign(16, 0.01);
        plot.setDetail(dense);
        QCOMPARE(plot.measurementRange(), measurement);
        shiftDrag(&plot, rowPosition(plot, 4, 8), rowPosition(plot, 5, 8));
        QCOMPARE(*plot.measurementRange(), (rf::FrameRange{384, 896}));
        plot.setViewport({256, 1280});
        QCOMPARE(*plot.measurementRange(), (rf::FrameRange{384, 896}));
        QVERIFY(plot.measurementText().contains("Duration: 2 s"));
    }
    void waterfallDetailCancellation()
    {
        QTemporaryDir directory;
        auto recording = std::make_shared<rf::Recording>(
            toneRecording(directory.filePath("tones.iq"), std::vector<int>(512, 8)));
        rf::DspSettings settings;
        settings.fftSize = 256;
        rf::AnalysisController controller;
        QSignalSpy ready(&controller, &rf::AnalysisController::waterfallReady);
        for (int index = 0; index < 20; ++index)
            controller.waterfall(recording, settings,
                                 {{static_cast<std::uint64_t>(index * 256),
                                   static_cast<std::uint64_t>((index + 64) * 256)}, 0, 0, 256, 128, false});
        const rf::FrameRange last{8192, 16384};
        const auto generation = controller.waterfall(recording, settings, {last, 0, 0, 256, 128, false});
        QTRY_VERIFY_WITH_TIMEOUT(!ready.empty() && ready.last().at(0).toULongLong() == generation, 5000);
        const auto result = qvariant_cast<std::shared_ptr<const rf::PreviewResult>>(ready.last().at(1));
        QCOMPARE(result->range, last);
        QVERIFY(result->complete);
    }
    void controllerProcessingLifecycle()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("processing.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(4LL * 1024 * 1024 * 1024));
        file.close();
        rf::RecordingDescriptor descriptor;
        descriptor.path = file.fileName();
        auto recording = std::make_shared<rf::Recording>(descriptor);
        rf::AnalysisController controller;
        WorkerSignals observed(controller);
        QSignalSpy activity(&observed, &WorkerSignals::processingChanged);
        QSignalSpy previews(&observed, &WorkerSignals::previewReady);
        QSignalSpy failures(&observed, &WorkerSignals::failed);
        rf::DspSettings settings;
        controller.average(recording, {0, recording->frameCount()}, settings);
        QTRY_COMPARE(activity.count(), 1);
        QVERIFY(activity.at(0).at(0).toBool());
        controller.preview(recording, {0, 8192}, settings);
        QTRY_COMPARE(previews.count(), 1);
        QTRY_COMPARE(activity.count(), 2);
        QVERIFY(!activity.at(1).at(0).toBool()); // Replacement stays active until the latest job ends.
        controller.preview(recording, {0, 8192}, settings); // Cache hits also return to idle.
        QTRY_COMPARE(previews.count(), 2);
        QTRY_COMPARE(activity.count(), 4);
        QVERIFY(activity.at(2).at(0).toBool());
        QVERIFY(!activity.at(3).at(0).toBool());
        controller.preview(recording, {0, 1}, settings);
        QTRY_COMPARE(failures.count(), 1);
        QTRY_COMPARE(activity.count(), 6);
        QVERIFY(activity.at(4).at(0).toBool());
        QVERIFY(!activity.at(5).at(0).toBool());
        controller.average(recording, {0, recording->frameCount()}, settings);
        QTRY_COMPARE(activity.count(), 7);
        controller.cancel();
        QTRY_COMPARE(activity.count(), 8);
        QVERIFY(!activity.at(7).at(0).toBool());
        // Cancel immediately, whether the request is still queued or already executing.
        controller.average(recording, {0, recording->frameCount()}, settings);
        controller.cancel();
        QTRY_COMPARE(activity.count(), 10);
        QVERIFY(activity.at(8).at(0).toBool());
        QVERIFY(!activity.at(9).at(0).toBool());
    }
    void backgroundProcessingSpinner()
    {
        QTemporaryDir directory;
        const auto preferences = directory.filePath("preferences.json");
        rf::Preferences saved;
        saved.dsp.fftSize = 65536;
        saved.dsp.overlapPercent = 0;
        rf::savePreferences(preferences, saved);
        rf::MainWindow window(nullptr, preferences);
        window.show();
        auto *spinner = window.findChild<QWidget *>("backgroundProcessingSpinner");
        QVERIFY(spinner);
        auto *animation = spinner->findChild<QTimer *>();
        QVERIFY(animation);
        QVERIFY(!spinner->isVisible());
        QVERIFY(!animation->isActive());
        QFile file(directory.filePath("minimap.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(4LL * 1024 * 1024 * 1024));
        file.close();
        rf::RecordingDescriptor descriptor;
        descriptor.path = file.fileName();
        window.openRecording(descriptor);
        QTRY_VERIFY(spinner->isVisible());
        QVERIFY(animation->isActive());
        auto *minimap = window.findChild<rf::WaterfallMinimap *>("waterfallMinimap");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult() && minimap->snapshot(), 10000);
        QVERIFY(!minimap->snapshot()->complete);
        QVERIFY(spinner->isVisible()); // The initial analysis finished, but the minimap is still scanning.
        const auto firstFrame = spinner->grab().toImage();
        QTest::qWait(170);
        QVERIFY(spinner->grab().toImage() != firstFrame);
        const auto screenshots = qEnvironmentVariable("RF_TEST_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            QVERIFY(window.statusBar()->grab().save(screenshots + "/processing-status-bar.png"));
        }
        // Replacing the source cancels old workers; the indicator clears after all of them stop.
        QFile small(directory.filePath("small.iq"));
        QVERIFY(small.open(QIODevice::WriteOnly));
        QCOMPARE(small.write(QByteArray::fromHex("00400000").repeated(65536 * 4)), qint64{65536 * 4 * 4});
        small.close();
        descriptor.path = small.fileName();
        window.openRecording(descriptor);
        auto *waterfall = window.findChild<rf::WaterfallPlot *>("waterfallPlot");
        QTRY_VERIFY_WITH_TIMEOUT(!window.isBusy() && window.previewResult() && minimap->snapshot() &&
            minimap->snapshot()->complete && waterfall->snapshot() &&
            waterfall->snapshot()->waterfallBand && !spinner->isVisible(), 10000);
        QVERIFY(!animation->isActive());
        // Catch even a brief spinner flash while hover FFTs update the spectrum.
        class ShowCounter : public QObject {
          public:
            int shows = 0;
            bool eventFilter(QObject *object, QEvent *event) override
            {
                if (event->type() == QEvent::Show)
                    ++shows;
                return QObject::eventFilter(object, event);
            }
        } counter;
        spinner->installEventFilter(&counter);
        const auto displayed = waterfall->snapshot();
        QCOMPARE(displayed->rowStarts.size(), std::size_t{4});
        for (std::size_t row = 1; row < displayed->rowStarts.size(); ++row) {
            moveMouse(waterfall, rowPosition(*waterfall, row, displayed->rowStarts.size()));
            QTRY_COMPARE(window.spectrumResult()->spectrumStart, displayed->rowStarts[row]);
            QCOMPARE(counter.shows, 0);
            QVERIFY(!spinner->isVisible());
            QVERIFY(!animation->isActive());
        }
    }
    void controllerCancellation()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("large.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(4LL * 1024 * 1024 * 1024));
        file.close();
        auto descriptor = rf::RecordingDescriptor{};
        descriptor.path = file.fileName();
        auto recording = std::make_shared<rf::Recording>(descriptor);
        rf::AnalysisController controller;
        WorkerSignals observed(controller);
        QSignalSpy averages(&observed, &WorkerSignals::averageReady);
        QSignalSpy previews(&observed, &WorkerSignals::previewReady);
        rf::DspSettings settings;
        settings.fftSize = 4096;
        controller.average(recording, {0, recording->frameCount()}, settings);
        QTest::qWait(30);
        const auto generation = controller.preview(recording, {8192, 16384}, settings);
        QTRY_COMPARE_WITH_TIMEOUT(previews.count(), 1, 10000);
        QCOMPARE(previews.at(0).at(0).toULongLong(), generation);
        QCOMPARE(averages.count(), 0);
    }
    void tinyImportAndPngMetadata()
    {
        QTemporaryDir directory;
        QFile file(directory.filePath("tiny.iq"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray::fromHex("00400000").repeated(16));
        file.close();
        rf::RecordingDescriptor descriptor;
        descriptor.path = file.fileName();
        rf::AnalysisController controller;
        WorkerSignals observed(controller);
        QSignalSpy opened(&observed, &WorkerSignals::recordingOpened);
        QSignalSpy waveform(&observed, &WorkerSignals::waveformReady);
        QSignalSpy finished(&observed, &WorkerSignals::finished);
        QSignalSpy failed(&observed, &WorkerSignals::failed);
        controller.inspect(descriptor);
        QTRY_COMPARE_WITH_TIMEOUT(waveform.count(), 1, 5000);
        QCOMPARE(opened.count(), 1);
        QCOMPARE(failed.count(), 0);
        const auto result =
            qvariant_cast<std::shared_ptr<const rf::WaveformResult>>(waveform.at(0).at(1));
        QCOMPARE(result->points.size(), std::size_t{16});
        QCOMPARE(result->points[0].minI, 0.5);
        rf::PngRequest request;
        request.image = QImage(100, 80, QImage::Format_RGB32);
        request.image.fill(Qt::red);
        request.metadata = {{"unit", "dBFS"}, {"start", "9007199254740993"}};
        request.output = directory.filePath("plot.png");
        controller.png(request);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        const QImage restored(request.output);
        QVERIFY(!restored.isNull());
        QVERIFY(restored.text("CroccoSpectrum").contains("9007199254740993"));
        controller.png(request);
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 5000);
        QCOMPARE(QImage(request.output), restored);
    }
};
QTEST_MAIN(UiTests)
#include "UiTests.moc"
