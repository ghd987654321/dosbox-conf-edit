#include <QApplication>
#include <QMainWindow>
#include <QTabWidget>
#include <QFormLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QTextEdit>
#include <QPushButton>
#include <QFileDialog>
#include <QLabel>
#include <QHash>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFile>
#include <QTextStream>
#include <QMessageBox>
#include <QDir>
#include <QStyle>
#include <QIcon>
#include <QCloseEvent>
#include <QTabBar>
#include <QShortcut>
#include <QKeySequence>
#include <QMetaProperty>
#include <QFileInfo>
#include <QSaveFile>
#include <QStringList>
#include <QSet>
#include <iostream>

const QString CONF_FILTER = "Dosbox configuration file (*.conf);;Any file (*)";

// ----------------------------------------------------------------------------
// Custom Widgets
// ----------------------------------------------------------------------------

class ResolutionWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(QString value READ value WRITE setValue USER true NOTIFY changed)
    QComboBox mode;
    QSpinBox width;
    QSpinBox height;
    QHBoxLayout layout{this};

public:
    ResolutionWidget(QWidget* parent = nullptr) : QWidget(parent) {
        layout.setContentsMargins(0, 0, 0, 0);
        mode.addItems({"original", "desktop", "fixed"});
        
        width.setRange(320, 7680); 
        height.setRange(200, 4320);
        
        layout.addWidget(&mode); 
        layout.addWidget(&width); 
        layout.addWidget(new QLabel("x")); 
        layout.addWidget(&height);

        auto toggle = [this]() {
            bool isFixed = (mode.currentText() == "fixed");
            width.setEnabled(isFixed); 
            height.setEnabled(isFixed);
            emit changed();
        };

        connect(&mode, &QComboBox::currentTextChanged, toggle);
        connect(&width, &QSpinBox::valueChanged, this, &ResolutionWidget::changed);
        connect(&height, &QSpinBox::valueChanged, this, &ResolutionWidget::changed);
        toggle();
    }

    QString value() const { 
        if (mode.currentText() == "fixed") {
            return QString("%1x%2").arg(width.value()).arg(height.value());
        }
        return mode.currentText(); 
    }

    void setValue(const QString& v) {
        const QSignalBlocker b(this);
        if (v.contains(QLatin1Char('x'))) {
            mode.setCurrentText("fixed");
            QStringList p = v.split(QLatin1Char('x'));
            if (p.size() == 2) { 
                width.setValue(p[0].toInt()); 
                height.setValue(p[1].toInt()); 
            }
        } else {
            mode.setCurrentText(v);
        }
        
        bool isFixed = (mode.currentText() == "fixed");
        width.setEnabled(isFixed); 
        height.setEnabled(isFixed);
    }

signals: 
    void changed();
};

class PriorityWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(QString value READ value WRITE setValue USER true NOTIFY changed)
    QComboBox focus; 
    QComboBox background;
    QHBoxLayout layout{this};

public:
    PriorityWidget(QWidget* p = nullptr) : QWidget(p) {
        layout.setContentsMargins(0, 0, 0, 0);
        QStringList opts = {"lowest", "lower", "normal", "higher", "highest", "trapped"};
        
        focus.addItems(opts); 
        background.addItems(opts);
        
        layout.addWidget(&focus);
        layout.addWidget(new QLabel(",")); 
        layout.addWidget(&background);
        
        connect(&focus, &QComboBox::currentTextChanged, this, &PriorityWidget::changed);
        connect(&background, &QComboBox::currentTextChanged, this, &PriorityWidget::changed);
    }

    QString value() const { 
        return focus.currentText() + "," + background.currentText(); 
    }

    void setValue(const QString& v) {
        const QSignalBlocker b(this);
        QStringList pts = v.split(QLatin1Char(','));
        if (pts.size() >= 1) focus.setCurrentText(pts[0].trimmed());
        if (pts.size() >= 2) background.setCurrentText(pts[1].trimmed());
    }

signals: 
    void changed();
};

class SerialWidget : public QWidget {
    Q_OBJECT
    Q_PROPERTY(QString value READ value WRITE setValue USER true NOTIFY changed)
    QComboBox mode;
    QLineEdit params;
    QHBoxLayout layout{this};

public:
    SerialWidget(QWidget* p = nullptr) : QWidget(p) {
        layout.setContentsMargins(0, 0, 0, 0);
        mode.addItems({"dummy", "disabled", "modem", "nullmodem", "directserial"});
        params.setPlaceholderText("Manual parameters (e.g. realport:COM1)");
        
        layout.addWidget(&mode); 
        layout.addWidget(&params);
        
        connect(&mode, &QComboBox::currentTextChanged, this, &SerialWidget::changed);
        connect(&params, &QLineEdit::textChanged, this, &SerialWidget::changed);
    }

    QString value() const { 
        if (params.text().isEmpty()) return mode.currentText();
        return mode.currentText() + " " + params.text(); 
    }

    void setValue(const QString& v) {
        const QSignalBlocker b(this);
        QStringList pts = v.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (pts.isEmpty()) return;
        mode.setCurrentText(pts.takeFirst());
        params.setText(pts.join(QLatin1Char(' ')));
    }

signals: 
    void changed();
};

// ----------------------------------------------------------------------------
// DosBoxEditor
// ----------------------------------------------------------------------------

class DosBoxEditor : public QMainWindow {
    Q_OBJECT
    QTabWidget tabs{this};
    QTextEdit autoexecEdit;
    
    // Converted to QHash for significantly faster O(1) lookups
    QHash<QString, QHash<QString, QWidget*>> controls;
    QHash<QString, QHash<QString, QString>> tooltips; 
    
    QStringList fileLines;                          
    QHash<QString, QString> originalState;
    QString currentFilePath;

    QPushButton *saveBtn = nullptr;
    QPushButton *saveAsBtn = nullptr;
    QShortcut *saveShortcut = nullptr;
    QShortcut *saveAsShiftShortcut = nullptr;

public:
    DosBoxEditor() {
        setCentralWidget(&tabs);
        setupFileTab(); 
        setupShortcuts();
        originalState = getCurrentState();
        updateWindowTitle();
        syncSize();
        updateSaveActions();
    }

    void openFile(const QString& path) {
        if (!maybeSave())
            return;
        
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QMessageBox::critical(this, "Error", "Could not open file:\n" + file.errorString());
            return;
        }

        ensureConfigTabsCreated();
        updateSaveActions();

        currentFilePath = QFileInfo(file).absoluteFilePath();
        QTextStream in(&file);
        
        QString currentSection;
        QStringList autoexecLines;
        bool inAuto = false;
        fileLines.clear(); 
        
        while (!in.atEnd()) {
            QString line = in.readLine();
            QString trimmed = line.trimmed();
            
            // Section Header check
            if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'))) {
                currentSection = trimmed.mid(1, trimmed.length() - 2).toLower();
                inAuto = (currentSection == "autoexec");
                if (inAuto) {
                    fileLines.append(line);
                    continue;
                }
            }
            
            if (inAuto) {
                autoexecLines.append(line);
            } else {
                fileLines.append(line);
                
                int eqIdx = line.indexOf(QLatin1Char('='));
                if (!trimmed.isEmpty() && !trimmed.startsWith(QLatin1Char('#')) && eqIdx != -1) {
                    QString k = line.left(eqIdx).trimmed().toLower();
                    if (controls.contains(currentSection) && controls[currentSection].contains(k)) {
                        QString fullVal = line.mid(eqIdx + 1).trimmed();
                        // Strip inline comments for UI
                        int hashIdx = fullVal.indexOf(QLatin1Char('#'));
                        QString valOnly = (hashIdx != -1) ? fullVal.left(hashIdx).trimmed() : fullVal;
                        setVal(controls[currentSection][k], valOnly);
                    }
                }
            }
        }
        
        autoexecEdit.setPlainText(autoexecLines.join(QLatin1Char('\n')));
        
        originalState = getCurrentState(); 
        updateWindowTitle(); 
        tabs.setCurrentIndex(1);
        syncSize();
    }

public slots:
    void updateWindowTitle() {
        QString t = "DOSBox Configuration File Editor";
        if (!currentFilePath.isEmpty() && getCurrentState() != originalState) {
            t.prepend("* ");
        }
        if (!currentFilePath.isEmpty()) {
            t += " - " + currentFilePath;
        }
        setWindowTitle(t);
    }

protected:
    void closeEvent(QCloseEvent *event) override {
        if (maybeSave()) {
            event->accept();
        } else {
            event->ignore();
        }
    }

private:
    static QString getVal(const QWidget* w) {
        QVariant v = w->metaObject()->userProperty().read(w);
        return (v.typeId() == QMetaType::Bool) ? (v.toBool() ? "true" : "false") : v.toString();
    }

    void setVal(QWidget* w, const QString& v) {
        const QSignalBlocker b(w);
        
        if (w->objectName() == "scaler") {
            bool isForced = v.contains("forced");
            QString base = v; 
            base = base.remove("forced").trimmed();
            
            static_cast<QComboBox*>(w)->setCurrentText(base);
            
            if (controls["render"].contains("forced")) {
                QCheckBox* cb = qobject_cast<QCheckBox*>(controls["render"]["forced"]);
                if (cb) {
                    const QSignalBlocker b2(cb);
                    cb->setChecked(isForced);
                }
            }
            return;
        }
        
        QMetaProperty p = w->metaObject()->userProperty();
        if (p.typeId() == QMetaType::Bool) {
            p.write(w, v.toLower() == "true");
        } else if (p.typeId() == QMetaType::Int) {
            p.write(w, v.toInt());
        } else {
            p.write(w, v);
        }
    }

    QHash<QString, QString> getCurrentState() const {
        QHash<QString, QString> cur;
        for (auto it = controls.begin(); it != controls.end(); ++it) {
            for (auto fit = it.value().begin(); fit != it.value().end(); ++fit) {
                cur[it.key() + "/" + fit.key()] = getVal(fit.value());
            }
        }
        cur["autoexec"] = autoexecEdit.toPlainText().trimmed();
        return cur;
    }

    void syncSize() {
        int minW = tabs.tabBar()->sizeHint().width() + 40; 
        tabs.setMinimumWidth(minW);
        this->adjustSize();
    }

    void setupShortcuts() {
        new QShortcut(QKeySequence::New, this, [this](){ onNew(); });
        new QShortcut(QKeySequence::Open, this, [this](){ onOpen(); });
        new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_D), this, [this](){ onOpenDefault(); });
        saveShortcut = new QShortcut(QKeySequence::Save, this, [this](){ saveFile(false); });
        saveAsShiftShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), this, [this](){ saveFile(true); });
    }

    void onNew() { 
        if (maybeSave()) { 
            ensureConfigTabsCreated();
            updateSaveActions();
            currentFilePath.clear(); 
            autoexecEdit.clear(); 
            fileLines.clear(); 
            originalState = getCurrentState(); 
            updateWindowTitle(); 
            tabs.setCurrentIndex(1); 
            syncSize(); 
        } 
    }
    
    void onOpen() { 
        QString p = QFileDialog::getOpenFileName(this, "Open", "", CONF_FILTER); 
        if (!p.isEmpty()) openFile(p); 
    }
    
    void onOpenDefault() { 
        QString dp = getDefaultPath(); 
        if (QFile::exists(dp)) {
            openFile(dp); 
        } else {
            QMessageBox::critical(this, "Error", "Not found."); 
        }
    }

    static QString getDefaultPath() {
#ifdef Q_OS_WIN
        return QDir::toNativeSeparators(QDir::homePath() + "/AppData/Local/DOSBox/dosbox-0.74-3.conf");
#elifdef Q_OS_MACOS
        return QDir::homePath() + "/Library/Preferences/DOSBox 0.74-3 Preferences";
#else
        return QDir::homePath() + "/.dosbox/dosbox-0.74-3.conf";
#endif
    }

    bool maybeSave() {
        if (getCurrentState() == originalState) return true;
        
        auto r = QMessageBox::warning(this, "Unsaved Changes", 
                                      "Save changes to " + (currentFilePath.isEmpty() ? "New File" : QFileInfo(currentFilePath).fileName()) + "?", 
                                      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        
        if (r == QMessageBox::Save) return saveFile(false);
        return r == QMessageBox::Discard;
    }

    bool saveFile(bool saveAs) {
        QString p = (currentFilePath.isEmpty() || saveAs)
        ? QFileDialog::getSaveFileName(this, "Save", currentFilePath, CONF_FILTER)
        : currentFilePath;

        if (p.isEmpty()) return false;

        p = QFileInfo(p).absoluteFilePath();
        QSaveFile f(p);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QMessageBox::critical(this, "Error", "Could not save the file.");
            return false;
        }

        QTextStream out(&f);
        QStringList outLines;
        QSet<QString> writtenSections;
        QHash<QString, QSet<QString>> writtenKeys;

        struct Order { QString section; QStringList keys; };
        const QList<Order> layoutOrder = {
            {"sdl", {"fullscreen", "fulldouble", "fullresolution", "windowresolution", "output", "autolock", "sensitivity", "waitonerror", "priority", "mapperfile", "usescancodes"}},
            {"dosbox", {"language", "machine", "captures", "memsize"}},
            {"render", {"frameskip", "aspect", "scaler"}},
            {"cpu", {"core", "cputype", "cycles", "cycleup", "cycledown"}},
            {"mixer", {"nosound", "rate", "blocksize", "prebuffer"}},
            {"midi", {"mpu401", "mididevice", "midiconfig"}},
            {"sblaster", {"sbtype", "sbbase", "irq", "dma", "hdma", "sbmixer", "oplmode", "oplemu", "oplrate"}},
            {"gus", {"gus", "gusrate", "gusbase", "gusirq", "gusdma", "ultradir"}},
            {"speaker", {"pcspeaker", "pcrate", "tandy", "tandyrate", "disney"}},
            {"joystick", {"joysticktype", "timed", "autofire", "swap34", "buttonwrap"}},
            {"serial", {"serial1", "serial2", "serial3", "serial4"}},
            {"dos", {"xms", "ems", "umb", "keyboardlayout"}},
            {"ipx", {"ipx"}}
        };

        QString currentSection = "";
        bool inAutoexec = false;
        bool autoexecFound = false; // Track if we found it natively
        QString autoexecHeader = "[autoexec]";

        auto writeMissingKeys = [&](const QString& sec) {
            if (sec.isEmpty() || sec == "autoexec" || !controls.contains(sec)) return;
            QStringList keys;
            for (const auto& o : layoutOrder) { if (o.section == sec) { keys = o.keys; break; } }
            if (keys.isEmpty()) keys = controls[sec].keys();

            for (const QString& k : keys) {
                if (k == "forced" || !controls[sec].contains(k)) continue;
                if (!writtenKeys[sec].contains(k)) {
                    QString val = getVal(controls[sec][k]);
                    if (sec == "render" && k == "scaler" && controls["render"].contains("forced") && qobject_cast<QCheckBox*>(controls["render"]["forced"])->isChecked())
                        val += " forced";

                    if (tooltips.contains(sec) && tooltips[sec].contains(k) && !tooltips[sec][k].isEmpty()) {
                        QStringList tLines = tooltips[sec][k].split(QLatin1Char('\n'));
                        for (int i = 0; i < tLines.size(); ++i) {
                            if (i == 0) outLines.append("# " + k + ": " + tLines[i]);
                            else outLines.append("#   " + tLines[i]);
                        }
                    }

                    outLines.append(k + "=" + val);
                    writtenKeys[sec].insert(k);
                }
            }
        };

        for (int i = 0; i < fileLines.size(); ++i) {
            QString line = fileLines[i];
            QString trimmed = line.trimmed();

            if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'))) {
                QString newSec = trimmed.mid(1, trimmed.length() - 2).toLower();

                // FIX: Write missing keys for the PREVIOUS section before moving on
                if (!currentSection.isEmpty() && !inAutoexec) {
                    writeMissingKeys(currentSection);
                }

                if (newSec == "autoexec") {
                    inAutoexec = true;
                    autoexecFound = true;
                    autoexecHeader = line;
                    continue;
                }

                inAutoexec = false;
                currentSection = newSec;
                writtenSections.insert(currentSection);
                outLines.append(line);
                continue;
            }

            if (!inAutoexec) {
                int eqIdx = line.indexOf(QLatin1Char('='));
                if (!trimmed.isEmpty() && !trimmed.startsWith(QLatin1Char('#')) && eqIdx != -1) {
                    QString keyPart = line.left(eqIdx);
                    QString k = keyPart.trimmed().toLower();
                    if (controls.contains(currentSection) && controls[currentSection].contains(k)) {
                        QString val = getVal(controls[currentSection][k]);
                        if (currentSection == "render" && k == "scaler" && controls["render"].contains("forced") && qobject_cast<QCheckBox*>(controls["render"]["forced"])->isChecked())
                            val += " forced";

                        int hashIdx = line.mid(eqIdx + 1).indexOf(QLatin1Char('#'));
                        QString comment = (hashIdx != -1) ? (" " + line.mid(eqIdx + 1 + hashIdx).trimmed()) : "";
                        outLines.append(keyPart + "=" + val + comment);
                        writtenKeys[currentSection].insert(k);
                    } else outLines.append(line);
                } else outLines.append(line);
            }
        }

        // Catch the very last section if it wasn't autoexec
        if (!currentSection.isEmpty() && !inAutoexec) writeMissingKeys(currentSection);

        for (const auto& o : layoutOrder) {
            if (!writtenSections.contains(o.section)) {
                if (!outLines.isEmpty() && !outLines.last().isEmpty()) outLines.append("");
                outLines.append("[" + o.section + "]");
                if (o.section == "serial") {
                    outLines.append("# Serial Configuration: set type of device connected to com port.");
                    outLines.append("# Can be disabled, dummy, modem, nullmodem, directserial.");
                    outLines.append("# Additional parameters must be in the same line in the form of parameter:value.");
                    outLines.append("# Parameter for all types is irq (optional).");
                    outLines.append("# for directserial: realport (required), rxdelay (optional).");
                    outLines.append("# for modem: listenport (optional).");
                    outLines.append("# for nullmodem: server, rxdelay, txdelay, telnet, usedtr, transparent, port, inhsocket (all optional).");
                    outLines.append("# Example: serial1=modem listenport:5000");
                }
                writeMissingKeys(o.section);
            }
        }

        // FORCE autoexec to be the absolute last section
        if (!outLines.isEmpty() && !outLines.last().isEmpty()) outLines.append("");

        // FIX: Add respective comments if autoexec is newly generated
        if (!autoexecFound) {
            outLines.append("# Lines in this section will be run at startup.");
            outLines.append("# You can put your MOUNT lines here.");
        }

        outLines.append(autoexecHeader);
        outLines.append(autoexecEdit.toPlainText());

        for (const QString& l : outLines) out << l << "\n";

		f.commit();
        currentFilePath = p;
        originalState = getCurrentState();
        updateWindowTitle();
        return true;
    }

    void addOpt(QFormLayout* l, const QString& s, const QString& k, QWidget* w, const QString& t) {
        auto* lb = new QLabel(k); 
        lb->setToolTip(t);
        l->addRow(lb, w); 
        controls[s][k] = w;
        tooltips[s][k] = t; 
        
        QMetaProperty p = w->metaObject()->userProperty();
        if (p.hasNotifySignal()) {
            connect(w, p.notifySignal(), this, metaObject()->method(metaObject()->indexOfSlot("updateWindowTitle()")));
        }
    }

    void setupFileTab() {
        auto* fw = new QWidget(); 
        auto* fl = new QVBoxLayout(fw);
        
        auto* n = new QPushButton(QIcon::fromTheme("document-new", style()->standardIcon(QStyle::SP_FileIcon)), "New (Ctrl+N)");
        auto* o = new QPushButton(QIcon::fromTheme("document-open", style()->standardIcon(QStyle::SP_DirOpenIcon)), "Open (Ctrl+O)");
        auto* d = new QPushButton(QIcon::fromTheme("system-run", style()->standardIcon(QStyle::SP_ComputerIcon)), "Open Default System Config (Ctrl+D)\n(" + getDefaultPath() + ")");
        saveBtn = new QPushButton(QIcon::fromTheme("document-save", style()->standardIcon(QStyle::SP_DialogSaveButton)), "Save (Ctrl+S)");
        saveAsBtn = new QPushButton(QIcon::fromTheme("document-save-as", style()->standardIcon(QStyle::SP_DialogSaveButton)), "Save As... (Ctrl+Shift+S)");
        
        fl->addWidget(n); 
        fl->addWidget(o); 
        fl->addWidget(d); 
        fl->addWidget(saveBtn); 
        fl->addWidget(saveAsBtn); 
        fl->addStretch();
        
        tabs.addTab(fw, "File");
        
        connect(n, &QPushButton::clicked, this, &DosBoxEditor::onNew);
        connect(o, &QPushButton::clicked, this, &DosBoxEditor::onOpen);
        connect(d, &QPushButton::clicked, this, &DosBoxEditor::onOpenDefault);
        connect(saveBtn, &QPushButton::clicked, [this](){ saveFile(false); });
        connect(saveAsBtn, &QPushButton::clicked, [this](){ saveFile(true); });
    }

    void ensureConfigTabsCreated() {
        if (tabs.count() > 1) return; 

        // --- SDL ---
        auto* sdl = new QFormLayout();
        addOpt(sdl, "sdl", "fullscreen", new QCheckBox(), "Start dosbox directly in fullscreen. (Press ALT-Enter to go back)");
        addOpt(sdl, "sdl", "fulldouble", new QCheckBox(), "Use double buffering in fullscreen. It can reduce screen flickering, but it can also result in a slow DOSBox.");
        addOpt(sdl, "sdl", "fullresolution", new ResolutionWidget(), "What resolution to use for fullscreen: original, desktop or fixed size (e.g. 1024x768).\nUsing your monitor's native resolution (desktop) with aspect=true might give the best results.\nIf you end up with small window on a large screen, try an output different from surface.\nOn Windows 10 with display scaling (Scale and layout) set to a value above 100%, it is recommended\nto use a lower full/windowresolution, in order to avoid window size problems.");
        addOpt(sdl, "sdl", "windowresolution", new ResolutionWidget(), "Scale the window to this size IF the output device supports hardware scaling.\n(output=surface does not!)");
        
        auto* out = new QComboBox(); 
        out->addItems({"surface", "overlay", "opengl", "openglnb"});
        addOpt(sdl, "sdl", "output", out, "What video system to use for output.");
        
        addOpt(sdl, "sdl", "autolock", new QCheckBox(), "Mouse will automatically lock, if you click on the screen. (Press CTRL-F10 to unlock)");
        
        auto* sens = new QSpinBox(); 
        sens->setRange(1, 1000); 
        sens->setValue(100);
        addOpt(sdl, "sdl", "sensitivity", sens, "Mouse sensitivity.");
        
        addOpt(sdl, "sdl", "waitonerror", new QCheckBox(), "Wait before closing the console if dosbox has an error.");
        addOpt(sdl, "sdl", "priority", new PriorityWidget(), "Priority levels for dosbox. Second entry behind the comma is for when dosbox is not focused/minimized.");
        addOpt(sdl, "sdl", "mapperfile", new QLineEdit("mapper-0.74-3.map"), "File used to load/save the key/event mappings from.");
        addOpt(sdl, "sdl", "usescancodes", new QCheckBox(), "Avoid usage of symkeys, might not work on all operating systems.");
        
        auto* sw = new QWidget(); 
        sw->setLayout(sdl); 
        tabs.addTab(sw, "sdl");

        // --- DOSBOX ---
        auto* dbx = new QFormLayout();
        addOpt(dbx, "dosbox", "language", new QLineEdit(), "Select another language file.");
        
        auto* mc = new QComboBox(); 
        mc->addItems({"hercules","cga","tandy","pcjr","ega","vgaonly","svga_s3","svga_et3000","svga_et4000","svga_paradise","vesa_nolfb","vesa_oldvbe"});
        addOpt(dbx, "dosbox", "machine", mc, "The type of machine DOSBox tries to emulate.");
        
        addOpt(dbx, "dosbox", "captures", new QLineEdit("capture"), "Directory where things like wave, midi, screenshot get captured.");
        
        auto* mem = new QSpinBox(); 
        mem->setRange(1, 512); 
        mem->setValue(16);
        addOpt(dbx, "dosbox", "memsize", mem, "Amount of memory DOSBox has in megabytes.");
        
        auto* dw = new QWidget(); 
        dw->setLayout(dbx); 
        tabs.addTab(dw, "dosbox");

        // --- RENDER ---
        auto* rnd = new QFormLayout();
        auto* fs = new QSpinBox(); 
        fs->setRange(0, 999);
        addOpt(rnd, "render", "frameskip", fs, "How many frames DOSBox skips before drawing one.");
        addOpt(rnd, "render", "aspect", new QCheckBox(), "Do aspect correction, if your output method doesn't support scaling this can slow things down!");
        
        auto* scCont = new QWidget(); 
        auto* scLay = new QHBoxLayout(scCont);
        scLay->setContentsMargins(0, 0, 0, 0);
        
        auto* sc = new QComboBox(); 
        sc->setObjectName("scaler");
        sc->addItems({"none","normal2x","normal3x","advmame2x","advmame3x","advinterp2x","advinterp3x","hq2x","hq3x","2xsai","super2xsai","supereagle","tv2x","tv3x","rgb2x","rgb3x","scan2x","scan3x"});
        
        auto* forced = new QCheckBox("forced");
        scLay->addWidget(sc); 
        scLay->addWidget(forced);
        
        addOpt(rnd, "render", "scaler", scCont, "Scaler used to enlarge/enhance low resolution modes.\nIf 'forced' is appended, then the scaler will be used even if the result might not be desired.\nTo fit a scaler in the resolution used at full screen may require a border or\nside bars, to fill the screen entirely, depending on your hardware, a different scaler/fullresolution might work.");
        
        controls["render"]["scaler"] = sc; 
        controls["render"]["forced"] = forced;
        connect(sc, &QComboBox::currentTextChanged, this, &DosBoxEditor::updateWindowTitle);
        connect(forced, &QCheckBox::toggled, this, &DosBoxEditor::updateWindowTitle);

        auto* rw = new QWidget(); 
        rw->setLayout(rnd); 
        tabs.addTab(rw, "render");

        // --- CPU ---
        auto* cpu = new QFormLayout();
        auto* cr = new QComboBox(); 
        cr->addItems({"auto","dynamic","normal","simple"});
        addOpt(cpu, "cpu", "core", cr, "CPU Core used in emulation. auto will switch to dynamic if appropriate and available.");
        
        auto* ct = new QComboBox(); 
        ct->addItems({"auto","386","386_slow","486_slow","pentium_slow","386_prefetch"});
        addOpt(cpu, "cpu", "cputype", ct, "CPU Type used in emulation. auto is the fastest choice.");
        
        addOpt(cpu, "cpu", "cycles", new QLineEdit("auto"), "Amount of instructions DOSBox tries to emulate each millisecond.\nSetting this value too high results in sound dropouts and lags.\nMax safe cycle setting depends on your own computer.\nEven if actually higher than your machine can handle with the dynamic core (e.g. 100000).\nSetting it to 'auto' predicts the amount of cycles needed, which is a good expectation for most games.");
        
        auto* cu = new QSpinBox(); 
        cu->setRange(1, 1000000); 
        cu->setValue(1000);
        addOpt(cpu, "cpu", "cycleup", cu, "Amount of cycles to decrease/increase with keycombos.(CTRL-F11/CTRL-F12)");
        
        auto* cd = new QSpinBox(); 
        cd->setRange(1, 1000000); 
        cd->setValue(1000);
        addOpt(cpu, "cpu", "cycledown", cd, "Setting it lower than 100 will be a percentage.");
        
        auto* cw = new QWidget(); 
        cw->setLayout(cpu); 
        tabs.addTab(cw, "cpu");

        // --- MIXER ---
        auto* mix = new QFormLayout();
        addOpt(mix, "mixer", "nosound", new QCheckBox(), "Enable silent mode, sound is still emulated though.");
        
        auto* rt = new QComboBox(); 
        rt->addItems({"44100","48000","32000","22050","16000","11025","8000","49716"});
        addOpt(mix, "mixer", "rate", rt, "Mixer sample rate, setting any device's rate higher than this will probably lower their sound quality.");
        
        auto* bs = new QComboBox(); 
        bs->addItems({"1024","2048","4096","8192","512","256"});
        addOpt(mix, "mixer", "blocksize", bs, "Mixer block size, larger blocks might help sound stuttering but sound will also be more lagged.");
        
        auto* pb = new QSpinBox(); 
        pb->setRange(0, 1000);
        addOpt(mix, "mixer", "prebuffer", pb, "How many milliseconds of data to keep on top of the blocksize.");
        
        auto* mw = new QWidget(); 
        mw->setLayout(mix); 
        tabs.addTab(mw, "mixer");

        // --- MIDI ---
        auto* midi = new QFormLayout();
        auto* mpu = new QComboBox(); 
        mpu->addItems({"intelligent","uart","none"});
        addOpt(midi, "midi", "mpu401", mpu, "Type of MPU-401 to emulate.");
        
        auto* md = new QComboBox(); 
        md->addItems({"default","win32","alsa","oss","coreaudio","coremidi","none"});
        addOpt(midi, "midi", "mididevice", md, "Device that will receive the MIDI data from MPU-401.");
        
        addOpt(midi, "midi", "midiconfig", new QLineEdit(), "Special configuration options for the device driver. This is usually the id or part of the name of the device you want to use.\nSee the README for details.");
        
        auto* miw = new QWidget(); 
        miw->setLayout(midi); 
        tabs.addTab(miw, "midi");

       // --- SBLASTER ---
        auto* sb = new QFormLayout();
        auto* sbt = new QComboBox(); 
        sbt->addItems({"sb1","sb2","sbpro1","sbpro2","sb16","gb","none"});
        addOpt(sb, "sblaster", "sbtype", sbt, "Type of Soundblaster to emulate. gb is GameBlaster.");
        
        auto* sbbase = new QComboBox(); 
        sbbase->addItems({"220", "240", "260", "280", "2a0", "2c0", "2e0", "300"});
        addOpt(sb, "sblaster", "sbbase", sbbase, "The IO address of the soundblaster.");
        
        auto* sbirq = new QComboBox(); 
        sbirq->addItems({"7", "5", "3", "9", "10", "11", "12"});
        addOpt(sb, "sblaster", "irq", sbirq, "The IRQ number of the soundblaster.");
        
        auto* sbdma = new QComboBox(); 
        sbdma->addItems({"1", "5", "0", "3", "6", "7"});
        addOpt(sb, "sblaster", "dma", sbdma, "The DMA number of the soundblaster.");
        
        auto* sbhdma = new QComboBox(); 
        sbhdma->addItems({"5", "1", "0", "3", "6", "7"});
        addOpt(sb, "sblaster", "hdma", sbhdma, "The High DMA number of the soundblaster.");
        
        addOpt(sb, "sblaster", "sbmixer", new QCheckBox(), "Allow the soundblaster mixer to modify the DOSBox mixer.");
        
        auto* om = new QComboBox(); 
        om->addItems({"auto","cms","opl2","dualopl2","opl3","none"});
        addOpt(sb, "sblaster", "oplmode", om, "Type of OPL emulation. On 'auto' the mode is determined by sblaster type. All OPL modes are Adlib-compatible, except for 'cms'.");
        
        auto* oe = new QComboBox(); 
        oe->addItems({"default", "compat", "fast"});
        addOpt(sb, "sblaster", "oplemu", oe, "Provider for the OPL emulation. compat might provide better quality (see oplrate as well).");
        
        auto* orate = new QComboBox(); 
        orate->addItems({"44100", "49716", "48000", "32000", "22050", "16000", "11025", "8000"});
        addOpt(sb, "sblaster", "oplrate", orate, "Sample rate of OPL music emulation. Use 49716 for highest quality.");
        
        auto* sbw = new QWidget(); 
        sbw->setLayout(sb); 
        tabs.addTab(sbw, "sblaster");

        // --- GUS ---
        auto* gus = new QFormLayout();
        addOpt(gus, "gus", "gus", new QCheckBox(), "Enable the Gravis Ultrasound emulation.");
        
        auto* gr = new QComboBox(); 
        gr->addItems({"44100","48000","32000","22050","16000","11025","8000","49716"});
        addOpt(gus, "gus", "gusrate", gr, "Sample rate of Ultrasound emulation.");
        
        auto* gbase = new QComboBox(); 
        gbase->addItems({"240","220","260","280","2a0","2c0","2e0","300"});
        addOpt(gus, "gus", "gusbase", gbase, "The IO base address of the Gravis Ultrasound.");
        
        auto* girq = new QComboBox(); 
        girq->addItems({"11","3","5","7","9","10","12","15"});
        addOpt(gus, "gus", "gusirq", girq, "The IRQ number of the Gravis Ultrasound.");
        
        auto* gdma = new QComboBox(); 
        gdma->addItems({"3","0","1","5","6","7"});
        addOpt(gus, "gus", "gusdma", gdma, "The DMA channel of the Gravis Ultrasound.");
        
        addOpt(gus, "gus", "ultradir", new QLineEdit("C:\\ULTRASND"), "Path to Ultrasound directory. In this directory there should be a MIDI directory that contains the patch files for GUS playback. \nPatch sets used with Timidity should work fine.");
        
        auto* gw = new QWidget(); 
        gw->setLayout(gus); 
        tabs.addTab(gw, "gus");

        // --- SPEAKER ---
        auto* spk = new QFormLayout();
        addOpt(spk, "speaker", "pcspeaker", new QCheckBox(), "Enable PC-Speaker emulation.");
        
        auto* pr = new QComboBox(); 
        pr->addItems({"44100","48000","32000","22050","16000","11025","8000","49716"});
        addOpt(spk, "speaker", "pcrate", pr, "Sample rate of the PC-Speaker sound generation.");
        
        auto* tdy = new QComboBox(); 
        tdy->addItems({"auto","on","off"});
        addOpt(spk, "speaker", "tandy", tdy, "Enable Tandy Sound System emulation. For 'auto', emulation is present only if machine is set to 'tandy'.");
        
        auto* tr = new QComboBox(); 
        tr->addItems({"44100","48000","32000","22050","16000","11025","8000","49716"});
        addOpt(spk, "speaker", "tandyrate", tr, "Sample rate of the Tandy 3-Voice generation.");
        addOpt(spk, "speaker", "disney", new QCheckBox(), "Enable Disney Sound Source emulation. (Covox Voice Master and Speech Thing compatible).");
        
        auto* spkw = new QWidget(); 
        spkw->setLayout(spk); 
        tabs.addTab(spkw, "speaker");

        // --- JOYSTICK ---
        auto* joy = new QFormLayout();
        auto* jt = new QComboBox(); 
        jt->addItems({"auto","none","2axis","4axis","4axis_2","fcs","ch"});
        addOpt(joy, "joystick", "joysticktype", jt, "Type of joystick to emulate: auto (default), none, 2axis (two joysticks),\n4axis (one joystick, first two axis), 4axis_2 (second joystick, axis three and four),\nfcs (Thrustmaster), ch (CH Flightstick).\nnone disables joystick emulation.\nauto chooses emulation depending on real joystick(s) enjoyed.\n(remember to reset dosbox's mapperfile if you saved it before)");
        
        addOpt(joy, "joystick", "timed", new QCheckBox(), "enable timed intervals for axis. Experiment with this option, if your joystick drifts (default: true).");
        addOpt(joy, "joystick", "autofire", new QCheckBox(), "continuously fires as long as you keep the button pressed.");
        addOpt(joy, "joystick", "swap34", new QCheckBox(), "swap the 3rd and the 4th axis. can be useful for certain joysticks.");
        addOpt(joy, "joystick", "buttonwrap", new QCheckBox(), "enable button wrapping at the number of emulated buttons.");
        
        auto* jw = new QWidget(); 
        jw->setLayout(joy); 
        tabs.addTab(jw, "joystick");

        // --- SERIAL ---
        auto* serMain = new QVBoxLayout();
        auto* serExpl = new QLabel(
            "Serial Configuration: set type of device connected to com port.\n"
            "Can be disabled, dummy, modem, nullmodem, directserial.\n"
            "Additional parameters must be in the same line in the form of parameter:value.\n"
            "Parameter for all types is irq (optional).\n"
            "for directserial: realport (required), rxdelay (optional).\n"
            "for modem: listenport (optional).\n"
            "for nullmodem: server, rxdelay, txdelay, telnet, usedtr, transparent, port, inhsocket (all optional).\n"
            "Example: serial1=modem listenport:5000"
        );
        serExpl->setWordWrap(true);
        serMain->addWidget(serExpl);
        
        auto* serForm = new QFormLayout();
        for (int i : {1, 2, 3, 4}) {
            addOpt(serForm, "serial", QString("serial%1").arg(i), new SerialWidget(), "");
        }
        
        serMain->addLayout(serForm);
        serMain->addStretch();
        
        auto* serW = new QWidget(); 
        serW->setLayout(serMain);
        tabs.addTab(serW, "serial");

        // --- DOS ---
        auto* dos = new QFormLayout();
        addOpt(dos, "dos", "xms", new QCheckBox(), "Enable XMS support.");
        addOpt(dos, "dos", "ems", new QCheckBox(), "Enable EMS support.");
        addOpt(dos, "dos", "umb", new QCheckBox(), "Enable UMB support.");
        addOpt(dos, "dos", "keyboardlayout", new QLineEdit("auto"), "Language code of the keyboard layout (or none).");
        
        auto* dow = new QWidget(); 
        dow->setLayout(dos); 
        tabs.addTab(dow, "dos");

        // --- IPX ---
        auto* ipx = new QFormLayout();
        addOpt(ipx, "ipx", "ipx", new QCheckBox(), "Enable ipx over UDP/IP emulation.");
        
        auto* iw = new QWidget(); 
        iw->setLayout(ipx); 
        tabs.addTab(iw, "ipx");

        // --- AUTOEXEC ---
        connect(&autoexecEdit, &QTextEdit::textChanged, this, &DosBoxEditor::updateWindowTitle);
        int idx = tabs.addTab(&autoexecEdit, "autoexec");
        tabs.setTabToolTip(idx, "Lines in this section will be run at startup.\nYou can put your MOUNT lines here.");
    }

    void updateSaveActions() {
        bool hasContent = tabs.count() > 1;
        if (saveBtn) saveBtn->setEnabled(hasContent);
        if (saveAsBtn) saveAsBtn->setEnabled(hasContent);
        if (saveShortcut) saveShortcut->setEnabled(hasContent);
        if (saveAsShiftShortcut) saveAsShiftShortcut->setEnabled(hasContent);
    }
};

int main(int argc, char *argv[]) {
    if (argc > 2) {
        std::cerr << "Usage: " << argv[0] << " [config_file]" << std::endl;
        return EXIT_FAILURE;
    }
    
    QApplication a(argc, argv);
    a.setWindowIcon(QIcon(":/icon.png"));
    
    DosBoxEditor w;
    if (argc == 2) {
        w.openFile(QString::fromLocal8Bit(argv[1]));
    }
    w.show();
    
    return a.exec();
}
#include "main.moc"