import SwiftUI
import AppKit

struct KlaraWaveLogo: View {
    var size: CGFloat = 24
    var dark: Bool = false

    var body: some View {
        Canvas { ctx, sz in
            let rect = CGRect(origin: .zero, size: sz)
            let rad = sz.width * 0.26
            let bgPath = Path(roundedRect: rect, cornerRadius: rad)
            ctx.fill(bgPath, with: .color(dark ? Color(red: 0.12, green: 0.14, blue: 0.18) : Color(red: 0.97, green: 0.98, blue: 1.0)))

            func wavePath(baseFrac: CGFloat, peakX: CGFloat, heightFrac: CGFloat) -> Path {
                var p = Path()
                let botY = sz.height * 0.78
                p.move(to: CGPoint(x: 0, y: botY))
                for i in 0...32 {
                    let t = CGFloat(i) / 32.0
                    let x = t * sz.width
                    let d = (t - peakX) / 0.34
                    let swell = exp(-d * d) * heightFrac * sz.height
                    let y = sz.height * baseFrac - swell
                    p.addLine(to: CGPoint(x: x, y: max(sz.height * 0.14, y)))
                }
                p.addLine(to: CGPoint(x: sz.width, y: botY))
                p.closeSubpath()
                return p
            }

            ctx.clip(to: bgPath)
            ctx.fill(wavePath(baseFrac: 0.62, peakX: 0.35, heightFrac: 0.30), with: .color(Color(red: 0.38, green: 0.76, blue: 1.0).opacity(0.55)))
            ctx.fill(wavePath(baseFrac: 0.66, peakX: 0.62, heightFrac: 0.36), with: .color(Color(red: 0.09, green: 0.53, blue: 1.0).opacity(0.80)))
            ctx.fill(wavePath(baseFrac: 0.72, peakX: 0.48, heightFrac: 0.20), with: .color(Color(red: 0.0, green: 0.36, blue: 0.88).opacity(0.95)))
        }
        .frame(width: size, height: size)
        .overlay(
            RoundedRectangle(cornerRadius: size * 0.26)
                .stroke(dark ? Color.white.opacity(0.14) : Color.blue.opacity(0.18), lineWidth: 1)
        )
    }
}

struct KlaraMainView: View {
    @Bindable var store: KlaraStore

    private var winBg: Color { store.darkTheme ? Color(red: 0.075, green: 0.082, blue: 0.098) : Color(red: 0.949, green: 0.957, blue: 0.973) }
    private var cardBg: Color { store.darkTheme ? Color(red: 0.114, green: 0.125, blue: 0.149) : Color.white }
    private var subBg: Color { store.darkTheme ? Color(red: 0.090, green: 0.098, blue: 0.118) : Color(red: 0.969, green: 0.976, blue: 0.988) }

    var body: some View {
        VStack(spacing: 12) {
            topStatusBar
            HStack(spacing: 12) {
                leftEqPane
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                rightMicPane
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
            }
        }
        .padding(12)
        .frame(minWidth: 1080, idealWidth: 1180, minHeight: 680, idealHeight: 720)
        .background(winBg)
        .preferredColorScheme(store.darkTheme ? .dark : .light)
    }

    private var topStatusBar: some View {
        HStack(spacing: 10) {
            KlaraWaveLogo(size: 26, dark: store.darkTheme)
            Text(store.L("清澜 Klara", "Klara"))
                .font(.system(size: 15, weight: .bold))

            Button(action: { store.toggleSystemEq() }) {
                HStack(spacing: 6) {
                    Circle()
                        .fill(store.systemEqActive ? Color.green : Color.orange)
                        .frame(width: 7, height: 7)
                    Text(store.systemEqActive
                         ? store.L("Klara 引擎运行中", "Klara Engine Active")
                         : store.L("启用系统 EQ (Process Tap)", "Enable System EQ"))
                        .font(.system(size: 12, weight: .medium))
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 6)
                .background((store.systemEqActive ? Color.green : Color.orange).opacity(0.14))
                .foregroundStyle(store.systemEqActive ? Color.green : Color.orange)
                .clipShape(RoundedRectangle(cornerRadius: 8))
            }
            .buttonStyle(.plain)

            if !store.systemEqStatusMsg.isEmpty {
                Text(store.systemEqStatusMsg)
                    .font(.caption)
                    .foregroundStyle(.orange)
                    .lineLimit(1)
            }

            Spacer()

            Button(action: { store.darkTheme.toggle() }) {
                Image(systemName: store.darkTheme ? "sun.max.fill" : "moon.fill")
                    .frame(width: 28, height: 28)
            }
            .buttonStyle(.bordered)

            Picker("", selection: $store.lang) {
                ForEach(KlaraLang.allCases) { l in
                    Text(l.nativeName).tag(l)
                }
            }
            .labelsHidden()
            .frame(width: 112)
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 9)
        .background(cardBg)
        .clipShape(RoundedRectangle(cornerRadius: 14))
        .shadow(color: .black.opacity(store.darkTheme ? 0.25 : 0.05), radius: 8, y: 2)
    }

    // MARK: Left EQ Studio
    private var leftEqPane: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text(store.L("EQ 调音台", "EQ Studio"))
                    .font(.system(size: 15, weight: .bold))
                Spacer()
                Text(String(format: "Preamp %+.1f dB", store.preampDb))
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(.secondary)
            }

            Picker("", selection: $store.eqMode) {
                Text(store.L("关闭 EQ (原声)", "EQ Off (Raw)")).tag(0)
                Text(store.L("自动检测游戏", "Auto Game")).tag(1)
                Text(store.L("强制一般 EQ", "Normal EQ")).tag(2)
                Text(store.L("强制游戏 EQ", "Game EQ")).tag(3)
            }
            .pickerStyle(.segmented)
            .onChange(of: store.eqMode) { _, _ in store.applyCurrentEqToEngine() }

            HStack(spacing: 8) {
                Text(store.L("输出:", "Out:")).foregroundStyle(.secondary).font(.subheadline)
                Picker("", selection: Binding(
                    get: { store.selectedOutputID },
                    set: { store.switchOutputDevice($0) }
                )) {
                    ForEach(store.outputDevices) { dev in
                        Text(dev.name).tag(dev.id)
                    }
                }
                .labelsHidden()
                Button(store.L("刷新", "Ref")) { store.refreshDevices() }
            }

            HStack(spacing: 8) {
                Text(store.L("预设:", "EQ:")).foregroundStyle(.secondary).font(.subheadline)
                Picker("", selection: Binding(
                    get: { store.selectedPresetID },
                    set: { store.selectPreset(id: $0) }
                )) {
                    ForEach(store.presets) { p in
                        Text(p.name).tag(p.id)
                    }
                }
                .labelsHidden()
                Button(store.L("归零", "Flat")) {
                    store.preampDb = 0.0
                    for i in store.bands.indices { store.bands[i].gainDb = 0.0 }
                    store.applyCurrentEqToEngine()
                }
            }

            // Authentic 48 kHz Cascaded RBJ Curve
            ZStack {
                RoundedRectangle(cornerRadius: 10).fill(subBg)
                Canvas { ctx, sz in
                    let midY = sz.height * 0.5
                    let padX: CGFloat = 12
                    let w = sz.width - padX * 2
                    let dbSpan: CGFloat = 14.0

                    // Grid lines (+6, 0, -6 dB)
                    for db in [-6.0, 0.0, 6.0] {
                        let y = midY - CGFloat(db) / dbSpan * (sz.height * 0.44)
                        var grid = Path()
                        grid.move(to: CGPoint(x: padX, y: y))
                        grid.addLine(to: CGPoint(x: sz.width - padX, y: y))
                        ctx.stroke(grid, with: .color(.secondary.opacity(db == 0 ? 0.30 : 0.14)), lineWidth: 1)
                    }

                    guard store.curveDb.count > 1 else { return }
                    var line = Path()
                    var fill = Path()
                    for (i, db) in store.curveDb.enumerated() {
                        let x = padX + CGFloat(i) / CGFloat(store.curveDb.count - 1) * w
                        let clamped = max(-dbSpan, min(dbSpan, db))
                        let y = midY - CGFloat(clamped) / dbSpan * (sz.height * 0.44)
                        if i == 0 {
                            line.move(to: CGPoint(x: x, y: y))
                            fill.move(to: CGPoint(x: x, y: midY))
                            fill.addLine(to: CGPoint(x: x, y: y))
                        } else {
                            line.addLine(to: CGPoint(x: x, y: y))
                            fill.addLine(to: CGPoint(x: x, y: y))
                        }
                    }
                    fill.addLine(to: CGPoint(x: padX + w, y: midY))
                    fill.closeSubpath()

                    let accent = (store.eqMode == 3) ? Color.orange : Color.accentColor
                    ctx.fill(fill, with: .color(accent.opacity(0.14)))
                    ctx.stroke(line, with: .color(accent), style: StrokeStyle(lineWidth: 2.2, lineCap: .round, lineJoin: .round))
                }
            }
            .frame(height: 168)

            // Interactive Parametric Band Sliders
            ScrollView {
                VStack(spacing: 8) {
                    HStack {
                        Text(store.L("总增益", "Preamp")).frame(width: 68, alignment: .leading).font(.caption)
                        Slider(value: $store.preampDb, in: -12...12, step: 0.1)
                            .onChange(of: store.preampDb) { _, _ in store.applyCurrentEqToEngine() }
                        Text(String(format: "%+.1f dB", store.preampDb)).frame(width: 58, alignment: .trailing).font(.caption.monospacedDigit())
                    }
                    ForEach($store.bands) { $band in
                        HStack {
                            Text(band.freqHz >= 1000 ? String(format: "%.1fk Hz", band.freqHz / 1000.0) : String(format: "%.0f Hz", band.freqHz))
                                .frame(width: 68, alignment: .leading).font(.caption.monospacedDigit())
                            Slider(value: $band.gainDb, in: -12...12, step: 0.1)
                                .onChange(of: band.gainDb) { _, _ in store.applyCurrentEqToEngine() }
                            Text(String(format: "%+.1f dB", band.gainDb)).frame(width: 58, alignment: .trailing).font(.caption.monospacedDigit())
                        }
                    }
                }
                .padding(10)
            }
            .background(subBg)
            .clipShape(RoundedRectangle(cornerRadius: 10))
        }
        .padding(14)
        .background(cardBg)
        .clipShape(RoundedRectangle(cornerRadius: 14))
    }

    // MARK: Right Microphone Studio
    private var rightMicPane: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text(store.L("麦克风处理引擎", "Microphone Studio"))
                    .font(.system(size: 15, weight: .bold))
                Text("Core Audio 48 kHz").font(.caption).foregroundStyle(.secondary)
                Spacer()
                Button(action: { store.toggleMicEngine() }) {
                    Text(store.micRunning ? store.L("运行中 · 停止", "Active · Stop") : store.L("启动引擎", "Start Mic"))
                        .font(.system(size: 12, weight: .semibold))
                        .padding(.horizontal, 12).padding(.vertical, 6)
                        .background(store.micRunning ? Color.green.opacity(0.16) : Color.accentColor)
                        .foregroundStyle(store.micRunning ? Color.green : Color.white)
                        .clipShape(RoundedRectangle(cornerRadius: 8))
                }
                .buttonStyle(.plain)
            }

            HStack(spacing: 8) {
                Text(store.L("输入麦:", "Input:")).foregroundStyle(.secondary).font(.subheadline)
                Picker("", selection: $store.selectedInputID) {
                    ForEach(store.inputDevices) { d in Text(d.name).tag(d.id) }
                }
                .labelsHidden()
                Toggle(store.L("监听耳返", "Sidetone"), isOn: $store.sidetoneEnabled)
                    .toggleStyle(.switch)
                    .controlSize(.small)
                    .onChange(of: store.sidetoneEnabled) { _, _ in store.pushMicConfig() }
            }

            // 18-Segment LED Level Meter
            HStack(spacing: 3) {
                let lit = Int(round(min(1.0, store.outputPeak * 1.6) * 18.0))
                ForEach(0..<18, id: \.self) { s in
                    RoundedRectangle(cornerRadius: 2)
                        .fill(s < lit ? (s < 12 ? Color.green : (s < 15 ? Color.orange : Color.red)) : Color.secondary.opacity(0.18))
                        .frame(height: 8)
                }
                Text(String(format: "VAD %.0f%%", store.vadProb * 100))
                    .font(.caption2.monospacedDigit()).foregroundStyle(.secondary).frame(width: 58, alignment: .trailing)
            }
            .padding(.horizontal, 10).padding(.vertical, 8)
            .background(subBg).clipShape(RoundedRectangle(cornerRadius: 8))

            Divider()

            // AI Denoise + Engine + 4 Sliders + 1st-Level Inline A/B Audition Bar
            HStack(spacing: 8) {
                Toggle(store.L("AI 降噪", "AI Denoise"), isOn: $store.aiDenoiseEnabled)
                    .toggleStyle(.switch).controlSize(.small)
                    .onChange(of: store.aiDenoiseEnabled) { _, _ in store.pushMicConfig() }

                Picker("", selection: $store.aiEngine) {
                    Text(store.isDeepFilterAvailable ? store.L("Klara 智能混合 (近远自适应)", "Klara Hybrid (Near + Far)")
                                                     : store.L("Klara 智能混合 (未下载)", "Klara Hybrid (Missing)")).tag(2)
                    Text(store.isDeepFilterAvailable ? "DeepFilterNet3" : "DeepFilterNet3 (Missing)").tag(0)
                    Text("RNNoise (~1% CPU)").tag(1)
                }
                .labelsHidden()
                .onChange(of: store.aiEngine) { _, _ in store.pushMicConfig() }

                Button("WAV A/B") { store.runOfflineWavTest() }
                    .help(store.L("离线 WAV 文件降噪测试", "Offline WAV denoise test"))
            }

            HStack(spacing: 10) {
                sliderRow(store.L("AI 降噪", "AI Denoise"), val: $store.aiStrength, range: 0...1, fmt: { "\(Int($0 * 100))%" })
                sliderRow(store.L("键盘过滤", "Key Gate"), val: $store.keyGate, range: 0...0.95, fmt: { "\(Int($0 * 100))%" })
            }
            HStack(spacing: 10) {
                sliderRow(store.L("输入增益", "Input Gain"), val: $store.inputGainDb, range: -12...24, fmt: { String(format: "%+.0f dB", $0) })
                sliderRow(store.L("房间去回声", "De-Reverb"), val: $store.dereverbAmount, range: 0...1, fmt: { "\(Int($0 * 100))%" })
            }

            // 1st-Level Inline A/B Audition + 4s Ambient Noise Learner (matches Windows 3-state high-contrast UI!)
            HStack(spacing: 6) {
                Button(action: {
                    if store.isRecordingAudition { store.micEngine.stopAuditionRecord() }
                    else { store.micEngine.startAuditionRecord() }
                }) {
                    HStack(spacing: 5) {
                        Circle().fill(store.isRecordingAudition ? Color.white : Color.red).frame(width: 7, height: 7)
                        Text(store.isRecordingAudition
                             ? String(format: "%.1fs", store.auditionDurationSec)
                             : store.L("录试听", "Record"))
                    }
                    .font(.caption.weight(.medium))
                    .padding(.horizontal, 10).padding(.vertical, 6)
                    .background(store.isRecordingAudition ? Color.red : subBg)
                    .foregroundStyle(store.isRecordingAudition ? Color.white : Color.primary)
                    .clipShape(RoundedRectangle(cornerRadius: 8))
                }.buttonStyle(.plain)

                Button(action: {
                    if store.isPlayingAudition { store.micEngine.stopAuditionPlayback() }
                    else { store.micEngine.startAuditionPlayback() }
                }) {
                    HStack(spacing: 5) {
                        Image(systemName: store.isPlayingAudition ? "stop.fill" : "play.fill")
                            .font(.system(size: 9))
                            .foregroundStyle(store.isPlayingAudition ? .white : .green)
                        Text(store.isPlayingAudition ? store.L("停止", "Stop") : store.L("循环试听", "Play Loop"))
                    }
                    .font(.caption.weight(.medium))
                    .padding(.horizontal, 10).padding(.vertical, 6)
                    .background(store.isPlayingAudition ? Color.green : subBg)
                    .foregroundStyle(store.isPlayingAudition ? Color.white : Color.primary)
                    .clipShape(RoundedRectangle(cornerRadius: 8))
                }
                .buttonStyle(.plain)
                .disabled(!store.hasAuditionClip && !store.isPlayingAudition)

                Picker("", selection: $store.auditionBypass) {
                    Text(store.L("原始干声", "Raw")).tag(true)
                    Text(store.L("降噪效果", "Denoised")).tag(false)
                }
                .pickerStyle(.segmented)
                .frame(width: 146)
                .disabled(!store.hasAuditionClip)
                .onChange(of: store.auditionBypass) { _, _ in store.pushMicConfig() }

                Spacer()

                if store.noiseProfileHas && !store.isSamplingNoise {
                    Button(action: { store.micEngine.toggleNoiseProfile() }) {
                        Text(store.noiseProfileActive ? store.L("噪音指纹", "Noise Filter") : store.L("指纹已停", "Filter Off"))
                            .font(.caption.weight(.medium))
                            .padding(.horizontal, 10).padding(.vertical, 6)
                            .background(store.noiseProfileActive ? Color.accentColor : subBg)
                            .foregroundStyle(store.noiseProfileActive ? Color.white : Color.secondary)
                            .clipShape(RoundedRectangle(cornerRadius: 8))
                    }.buttonStyle(.plain)
                    Button(action: { store.micEngine.clearNoiseProfile() }) {
                        Image(systemName: "xmark").font(.caption2).padding(6).background(subBg).clipShape(RoundedRectangle(cornerRadius: 7))
                    }.buttonStyle(.plain)
                } else {
                    Button(action: {
                        if store.isSamplingNoise { store.micEngine.cancelNoiseSample() }
                        else { store.micEngine.startNoiseSample() }
                    }) {
                        Text(store.isSamplingNoise
                             ? String(format: "%d%%", Int(store.noiseSampleProgress * 100))
                             : store.L("环境噪采样 4s", "Sample Noise 4s"))
                            .font(.caption.weight(.medium))
                            .padding(.horizontal, 10).padding(.vertical, 6)
                            .background(store.isSamplingNoise ? Color.accentColor : subBg)
                            .foregroundStyle(store.isSamplingNoise ? Color.white : Color.primary)
                            .clipShape(RoundedRectangle(cornerRadius: 8))
                    }.buttonStyle(.plain)
                }
            }

            Divider()

            // Voice Studio (5 Built-in Presets + Bidirectional 2D Pad + 4 Sliders)
            HStack(spacing: 6) {
                Toggle(store.L("专业人声美化", "Voice Studio"), isOn: $store.voiceFxEnabled)
                    .toggleStyle(.switch).controlSize(.small)
                    .onChange(of: store.voiceFxEnabled) { _, _ in store.pushMicConfig() }
                Spacer()
                let pNames = [
                    store.L("原声", "Flat"), store.L("磁性电台", "Radio"),
                    store.L("唱见棚感", "Singer"), store.L("清晰报点", "Comms"), store.L("模拟耳麦", "Headset")
                ]
                ForEach(0..<5, id: \.self) { i in
                    Button(pNames[i]) { store.applyVoicePreset(i) }
                        .font(.caption)
                        .padding(.horizontal, 8).padding(.vertical, 4)
                        .background(store.voiceFxEnabled && store.voicePresetIdx == i ? Color.accentColor : subBg)
                        .foregroundStyle(store.voiceFxEnabled && store.voicePresetIdx == i ? Color.white : Color.primary)
                        .clipShape(RoundedRectangle(cornerRadius: 7))
                        .buttonStyle(.plain)
                }
            }

            HStack(spacing: 12) {
                voice2DPad.frame(width: 170, height: 128)
                VStack(spacing: 8) {
                    sliderRow(store.L("美化总强度", "Studio Polish"), val: $store.masterPolish, range: 0...1,
                              fmt: { "\(Int($0 * 100))%" }, onEdit: { store.applyCoupledVoiceRadar() })
                    sliderRow(store.L("暖厚磁性", "Warmth"), val: $store.warmthAmount, range: 0...1,
                              fmt: { "\(Int($0 * 100))%" }, onEdit: { store.syncVoicePadFromSliders(updateX: true, updateY: false) })
                    sliderRow(store.L("高音柔化", "Smooth Highs"), val: $store.deEsserAmount, range: 0...1,
                              fmt: { "\(Int($0 * 100))%" }, onEdit: { store.syncVoicePadFromSliders(updateX: true, updateY: false) })
                    sliderRow(store.L("人声平稳", "Vocal Level"), val: $store.compAmount, range: 0...1,
                              fmt: { "\(Int($0 * 100))%" }, onEdit: { store.syncVoicePadFromSliders(updateX: false, updateY: true) })
                }
            }

            Spacer(minLength: 0)

            if !store.wavTestNotice.isEmpty {
                Text("WAV: \(store.wavTestNotice)").font(.caption2).foregroundStyle(.green)
            }
        }
        .padding(14)
        .background(cardBg)
        .clipShape(RoundedRectangle(cornerRadius: 14))
    }

    private func sliderRow(_ title: String, val: Binding<Double>, range: ClosedRange<Double>,
                           fmt: @escaping (Double) -> String, onEdit: (() -> Void)? = nil) -> some View {
        HStack(spacing: 6) {
            Text(title).font(.caption).lineLimit(1).frame(minWidth: 64, alignment: .leading)
            Slider(value: val, in: range)
                .controlSize(.small)
                .onChange(of: val.wrappedValue) { _, _ in
                    if let cb = onEdit { cb() } else { store.pushMicConfig() }
                }
            Text(fmt(val.wrappedValue)).font(.caption.monospacedDigit()).foregroundStyle(.secondary).frame(width: 44, alignment: .trailing)
        }
    }

    private var voice2DPad: some View {
        GeometryReader { geo in
            let w = geo.size.width, h = geo.size.height
            let dotX = CGFloat((store.colorX + 1.0) * 0.5) * (w - 28) + 14
            let dotY = CGFloat(1.0 - (store.colorY + 1.0) * 0.5) * (h - 28) + 14
            ZStack {
                RoundedRectangle(cornerRadius: 10).fill(subBg)
                Path { p in
                    p.move(to: CGPoint(x: 12, y: h / 2)); p.addLine(to: CGPoint(x: w - 12, y: h / 2))
                    p.move(to: CGPoint(x: w / 2, y: 18)); p.addLine(to: CGPoint(x: w / 2, y: h - 18))
                }.stroke(Color.secondary.opacity(0.22), lineWidth: 1)

                VStack {
                    Text(store.L("混响空间", "Space")).font(.caption2).foregroundStyle(.secondary)
                    Spacer()
                    Text(store.L("贴耳干声", "Close")).font(.caption2).foregroundStyle(.secondary)
                }.padding(.vertical, 4)

                HStack {
                    Text(store.L("暖厚", "Warm")).font(.caption2).foregroundStyle(.secondary)
                    Spacer()
                    Text(store.L("清亮", "Bright")).font(.caption2).foregroundStyle(.secondary)
                }.padding(.horizontal, 6)

                Circle().fill(Color.orange.opacity(0.22)).frame(width: 24, height: 24).position(x: dotX, y: dotY)
                Circle().fill(Color.white).frame(width: 13, height: 13).shadow(radius: 2).position(x: dotX, y: dotY)
                Circle().fill(Color.orange).frame(width: 8, height: 8).position(x: dotX, y: dotY)
            }
            .contentShape(Rectangle())
            .gesture(DragGesture(minimumDistance: 0).onChanged { g in
                store.colorX = max(-1.0, min(1.0, Double((g.location.x - 14) / max(1, w - 28)) * 2.0 - 1.0))
                store.colorY = max(-1.0, min(1.0, 1.0 - Double((g.location.y - 14) / max(1, h - 28)) * 2.0))
                store.applyCoupledVoiceRadar()
            })
        }
    }
}

// MARK: - MenuBarExtra Quick Flyout (macOS counterpart to Windows 100Hz Quick Flyout!)
struct KlaraMenuBarFlyout: View {
    @Bindable var store: KlaraStore
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                KlaraWaveLogo(size: 20, dark: store.darkTheme)
                Text(store.L("清澜 Klara", "Klara")).font(.headline)
                Spacer()
                Button(store.L("打开主窗口", "Open Window")) {
                    NSApp.activate(ignoringOtherApps: true)
                    openWindow(id: "main")
                }
                .buttonStyle(.borderedProminent)
                .controlSize(.small)
            }

            Divider()

            // Quick Output Device Switcher
            Text(store.L("输出设备", "Output Device")).font(.caption).foregroundStyle(.secondary)
            ForEach(store.outputDevices) { dev in
                Button(action: { store.switchOutputDevice(dev.id) }) {
                    HStack {
                        Image(systemName: dev.id == store.selectedOutputID ? "checkmark.circle.fill" : "speaker.wave.2")
                            .foregroundStyle(dev.id == store.selectedOutputID ? Color.accentColor : Color.secondary)
                        Text(dev.name).lineLimit(1)
                        Spacer()
                    }
                    .padding(.vertical, 4).padding(.horizontal, 6)
                    .background(dev.id == store.selectedOutputID ? Color.accentColor.opacity(0.12) : Color.clear)
                    .clipShape(RoundedRectangle(cornerRadius: 6))
                }
                .buttonStyle(.plain)
            }

            Divider()

            // EQ Preset Quick Picker
            HStack {
                Text(store.L("EQ 预设", "EQ Preset")).font(.caption).foregroundStyle(.secondary)
                Spacer()
                Picker("", selection: Binding(
                    get: { store.selectedPresetID },
                    set: { store.selectPreset(id: $0) }
                )) {
                    ForEach(store.presets) { p in Text(p.name).tag(p.id) }
                }
                .labelsHidden()
                .frame(width: 170)
            }

            // System Volume Slider + Wooden Droplet Pop
            HStack(spacing: 8) {
                Image(systemName: "speaker.wave.2.fill").foregroundStyle(.secondary)
                Slider(value: Binding(
                    get: { Double(store.systemVolume) },
                    set: { store.updateSystemVolume(Float($0), playPop: true) }
                ), in: 0...1)
                Text("\(Int(round(store.systemVolume * 100)))%")
                    .font(.caption.monospacedDigit()).frame(width: 34, alignment: .trailing)
            }

            // Mic Mute Toggle + Quit
            HStack {
                Button(action: { store.toggleMicMute() }) {
                    Label(store.micMuted ? store.L("已禁麦", "Mic Muted") : store.L("麦克风正常", "Mic Live"),
                          systemImage: store.micMuted ? "mic.slash.fill" : "mic.fill")
                }
                .tint(store.micMuted ? .red : .green)
                .buttonStyle(.bordered)
                .controlSize(.small)

                Spacer()

                Button(store.L("退出 清澜", "Quit Klara")) {
                    store.eqEngine.stop()
                    store.micEngine.stop()
                    NSApp.terminate(nil)
                }
                .buttonStyle(.plain)
                .foregroundStyle(.red)
                .font(.caption)
            }
        }
        .padding(14)
        .frame(width: 316)
    }
}
