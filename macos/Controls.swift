import ServiceManagement
import AppKit
import SwiftUI

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate {
    weak var studio: Studio?
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let studio else { return .terminateNow }
        if studio.busy {
            studio.stop()
            Task {
                while studio.busy { try? await Task.sleep(for: .milliseconds(100)) }
                studio.stop()
                sender.reply(toApplicationShouldTerminate: true)
            }
            return .terminateLater
        }
        studio.stop()
        return .terminateNow
    }
}

struct KlaraApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var appDelegate
    @StateObject private var studio = Studio()
    @Environment(\.openWindow) private var openWindow
    var body: some Scene {
        Window("Klara", id: "studio") {
            Controls(studio: studio)
                .onAppear { appDelegate.studio = studio }
                .onDisappear { studio.stopPlaying() }
        }
        .windowStyle(.hiddenTitleBar)
        .defaultSize(width: 1280, height: 708)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button("打开音频…") { studio.chooseFile() }
                    .keyboardShortcut("o").disabled(studio.locked)
            }
        }
        MenuBarExtra("Klara", systemImage: studio.muted ? "mic.slash.fill" : (studio.running ? "waveform.circle.fill" : "waveform.circle")) {
            Button("显示 Klara") { openWindow(id: "studio"); NSApp.activate() }
            if studio.running {
                Button(studio.muted ? "取消静音" : "静音") { studio.muted.toggle() }
                Button("停止处理") { studio.stop() }
            }
            Divider()
            Button("退出 Klara") { NSApp.terminate(nil) }.keyboardShortcut("q")
        }
    }
}

private extension Color {
    init(rgb: Int) {
        self.init(red: Double(rgb >> 16) / 255, green: Double((rgb >> 8) & 255) / 255, blue: Double(rgb & 255) / 255)
    }
}

struct Palette {
    let dark: Bool
    init(_ scheme: ColorScheme) { dark = scheme == .dark }
    var page: Color { Color(rgb: dark ? 0x101114 : 0xF1F3F7) }
    var card: Color { Color(rgb: dark ? 0x191B20 : 0xFBFCFE) }
    var well: Color { Color(rgb: dark ? 0x131519 : 0xF3F6FA) }
    var tile: Color { Color(rgb: dark ? 0x252831 : 0xEBEFF5) }
    var ink: Color { Color(rgb: dark ? 0xF3F5FA : 0x101723) }
    var muted: Color { Color(rgb: dark ? 0xA1A9BA : 0x60718C) }
    var line: Color { ink.opacity(0.055) }
    var blue: Color { Color(rgb: dark ? 0x60A5FF : 0x007AFF) }
    var primary: Color { Color(rgb: dark ? 0x256EF3 : 0x007AFF) }
    var green: Color { Color(rgb: dark ? 0x38CF70 : 0x17B359) }
    var orange: Color { Color(rgb: 0xFC7B00) }
}

extension View {
    func surface(_ colors: Palette, card: Bool = false, radius: CGFloat = 13) -> some View {
        let shape = RoundedRectangle(cornerRadius: radius)
        return background {
            shape.fill(card ? colors.card : colors.well).shadow(color: .black.opacity(card ? 0.10 : 0), radius: 2.5, y: 3)
        }
            .overlay(shape.strokeBorder(colors.line, lineWidth: 0.8).allowsHitTesting(false))
    }
}

struct TileStyle: ButtonStyle {
    enum Variant { case normal, soft, primary, green, stop }
    @Environment(\.colorScheme) private var scheme
    @Environment(\.isEnabled) private var enabled
    private let variant: Variant
    private let height: CGFloat
    init(_ variant: Variant = .normal, height: CGFloat = 26) {
        self.variant = variant
        self.height = height
    }
    func makeBody(configuration: Configuration) -> some View {
        let c = Palette(scheme)
        let tint: Color = switch variant {
        case .normal: c.ink
        case .soft: c.blue
        case .green: c.green
        default: .white
        }
        let fill: Color = switch variant {
        case .normal: c.tile
        case .soft, .green: tint.opacity(c.dark ? 0.2 : 0.10)
        case .stop: .red
        case .primary: c.primary
        }
        let shape = RoundedRectangle(cornerRadius: 8)
        configuration.label.padding(.horizontal, 10).frame(height: height)
            .foregroundStyle(tint).background(fill, in: shape)
            .overlay(shape.strokeBorder(tint.opacity(variant == .soft || variant == .green ? 0.22 : 0)))
            .contentShape(shape).opacity(!enabled ? 0.4 : (configuration.isPressed ? 0.65 : 1))
    }
}

struct DropMenu<Items: View>: View {
    @Environment(\.colorScheme) private var scheme
    @Environment(\.isEnabled) private var enabled
    let label: String
    let items: Items
    let height: CGFloat
    init(_ label: String, height: CGFloat = 26, @ViewBuilder items: () -> Items) {
        self.label = label
        self.items = items()
        self.height = height
    }
    var body: some View {
        let colors = Palette(scheme)
        Menu { items } label: {
            HStack(spacing: 3) {
                Text(label).lineLimit(1).truncationMode(.middle)
                Spacer(minLength: 0)
                Image(systemName: "chevron.down").font(.system(size: 9, weight: .semibold)).foregroundStyle(colors.muted)
            }.padding(.horizontal, 10).frame(maxWidth: .infinity).frame(height: height)
                .foregroundStyle(colors.ink).background(colors.tile, in: RoundedRectangle(cornerRadius: 8))
                .contentShape(Rectangle()).opacity(enabled ? 1 : 0.55)
        }.menuStyle(.button).menuIndicator(.hidden).buttonStyle(.plain).frame(maxWidth: .infinity).frame(height: height)
    }
}

struct DeviceMenu: View {
    let devices: [String: String]
    @Binding var choice: String
    var body: some View {
        DropMenu(devices[choice] ?? "请刷新设备") {
            ForEach(devices.keys.sorted(by: { devices[$0]! < devices[$1]! }), id: \.self) { id in
                Button(devices[id] ?? id) { choice = id }
            }
        }
    }
}

struct Switch: View {
    let label: String
    @Binding var value: Bool
    var blue = false
    @Environment(\.colorScheme) private var scheme
    var body: some View {
        let c = Palette(scheme)
        Button { value.toggle() } label: {
            HStack(spacing: 7) {
                Capsule().fill(value ? (blue ? c.blue : c.green) : c.muted.opacity(0.45))
                    .frame(width: 38, height: 21)
                    .overlay(alignment: value ? .trailing : .leading) { Circle().fill(.white).padding(2) }
                Text(label)
            }
        }.buttonStyle(.plain).fixedSize().accessibilityValue(value ? "开" : "关")
    }
}

struct FillSlider: View {
    @Environment(\.colorScheme) private var scheme
    let label: String
    @Binding var value: Float
    let range: ClosedRange<Float>
    let orange: Bool
    init(_ label: String, _ value: Binding<Float>, range: ClosedRange<Float> = 0...1, orange: Bool = false) {
        self.label = label
        _value = value
        self.range = range
        self.orange = orange
    }
    private var db: Bool { range.lowerBound < 0 }
    private var caption: String { db ? String(format: "%+.0f dB", value) : "\(Int((value * 100).rounded()))%" }
    private func set(_ newValue: Float) {
        let scale: Float = db ? 1 : 100
        value = min(range.upperBound, max(range.lowerBound, (newValue * scale).rounded() / scale))
    }
    var body: some View {
        let c = Palette(scheme)
        let span = range.upperBound - range.lowerBound
        GeometryReader { proxy in
            let width = proxy.size.width
            let fraction = CGFloat((value - range.lowerBound) / span)
            ZStack(alignment: .leading) {
                c.tile
                (orange ? c.orange : (c.dark ? Color(rgb: 0x4988F0) : c.blue))
                    .opacity(c.dark ? 0.8 : 0.16).frame(width: max(0, width * fraction))
                HStack {
                    Text(label)
                    Spacer(minLength: 2)
                    Text(caption).monospacedDigit().foregroundStyle(c.dark && fraction > 0.8 ? c.ink : c.muted)
                }.padding(.horizontal, 10)
            }.clipShape(RoundedRectangle(cornerRadius: 9)).contentShape(Rectangle())
                .gesture(DragGesture(minimumDistance: 0).onChanged { event in
                    set(range.lowerBound + Float(event.location.x / max(1, width)) * span)
                })
        }.frame(height: 26).accessibilityElement().accessibilityLabel(label).accessibilityValue(caption)
            .accessibilityAdjustableAction { direction in set(value + (direction == .increment ? 1 : -1) * (db ? 1 : 0.01)) }
    }
}

struct Controls: View {
    @ObservedObject var studio: Studio
    @AppStorage("darkTheme") private var dark = NSApp.effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
    @State private var shortcuts = false
    @State private var login = SMAppService.mainApp.status
    private var colors: Palette { Palette(dark ? .dark : .light) }
    private var playback: Bool { studio.running && studio.mode == .playback }
    private var microphone: Bool { studio.running && studio.mode == .microphone }
    private var showFile: Binding<Bool> {
        Binding(get: { studio.mode == .file }, set: { if !$0 && !studio.busy { studio.mode = .microphone } })
    }
    private var showIssue: Binding<Bool> {
        Binding(get: { studio.issue != nil }, set: { if !$0 { studio.issue = nil } })
    }

    var body: some View {
        VStack(spacing: 11) {
            toolbar.padding(.horizontal, 14).frame(height: 48).surface(colors, card: true, radius: 15)
            GeometryReader { proxy in
                HStack(spacing: 11) {
                    EqualizerPanel(studio: studio).frame(width: (proxy.size.width - 11) * 0.525)
                    MicrophonePanel(studio: studio, spacing: max(3, min(8, (proxy.size.height - 498) / 20)))
                }.frame(height: proxy.size.height)
            }
        }
        .padding(11).frame(minWidth: 1120, minHeight: 628)
        .buttonStyle(TileStyle()).font(.system(size: 12.5)).lineLimit(1)
        .foregroundStyle(colors.ink).tint(colors.blue).background(colors.page.ignoresSafeArea())
        .environment(\.colorScheme, dark ? .dark : .light).preferredColorScheme(dark ? .dark : .light)
        .onAppear { studio.detectGame() }
        .onReceive(NSWorkspace.shared.notificationCenter.publisher(for: NSWorkspace.didLaunchApplicationNotification)) { _ in studio.detectGame() }
        .onReceive(NSWorkspace.shared.notificationCenter.publisher(for: NSWorkspace.didTerminateApplicationNotification)) { _ in studio.detectGame() }
        .dropDestination(for: URL.self) { urls, _ in
            guard !studio.locked, let url = urls.first else { return false }
            studio.loadSource(url)
            return true
        }
        .sheet(isPresented: showFile) {
            files.interactiveDismissDisabled(studio.busy)
                .alert("Klara", isPresented: showIssue) { Button("好") {} } message: { Text(studio.issue ?? "") }
        }
        .alert("Klara", isPresented: Binding(get: { studio.mode != .file && studio.issue != nil }, set: { showIssue.wrappedValue = $0 })) {
            Button("好") {}
        } message: { Text(studio.issue ?? "") }
    }

    private var toolbar: some View {
        HStack(spacing: 6) {
            Button {
                if playback { studio.stop() } else { studio.mode = .playback; studio.start() }
            } label: {
                HStack(spacing: 6) {
                    Circle().fill(playback ? colors.green : colors.muted).frame(width: 7, height: 7)
                    Text(playback ? "Klara 引擎运行中" : "启动 Klara 系统 EQ")
                }.frame(width: 134)
            }.buttonStyle(TileStyle(playback ? .green : .normal, height: 30))
                .disabled(studio.busy || microphone || studio.outputs[studio.speaker] == nil && !playback)
                .help("处理其他应用的播放声音，需要系统音频录制权限。再次点击可停止。")
            Circle().fill(colors.blue).frame(width: 5, height: 5).padding(.leading, 9)
            Text(studio.mixer.mode == .off ? "原声" : (studio.mixer.playingGame ? "游戏EQ: " : "一般EQ: ") + studio.mixer.current.name)
                .foregroundStyle(colors.blue).truncationMode(.middle)
            Spacer(minLength: 6)
            Button("音频文件") { studio.mode = .file }.disabled(studio.locked)
            Button(studio.recordingNow ? "停止录音" : "降噪录音") {
                if studio.recordingNow { studio.stop() } else { studio.mode = .microphone; studio.start(record: true) }
            }.disabled(studio.locked && !studio.recordingNow)
            DropMenu("游戏自动切换 (\(studio.mixer.games.count))", height: 30) {
                Button("添加游戏应用…") { studio.addGame() }
                ForEach(studio.mixer.games.keys.sorted(), id: \.self) { id in
                    Button("移除 " + (studio.mixer.games[id] ?? id)) { studio.mixer.games[id] = nil; studio.detectGame() }
                }
            }.frame(width: 145)
            Button("快捷键 (3)") { shortcuts.toggle() }.popover(isPresented: $shortcuts) {
                Grid(alignment: .leading, horizontalSpacing: 24, verticalSpacing: 10) {
                    GridRow { Text("打开音频"); Text("⌘ O") }
                    GridRow { Text("麦克风引擎启停"); Text("⌘ ⇧ R") }
                    GridRow { Text("静音 / 取消静音"); Text("⌘ ⇧ M") }
                }.padding(18)
            }
            Button { dark.toggle() } label: {
                Image(systemName: dark ? "sun.max" : "moon").font(.system(size: 14)).foregroundStyle(dark ? .yellow : colors.ink)
            }.help("切换浅色或深色主题")
            Button { changeLogin() } label: {
                HStack(spacing: 5) {
                    Circle().fill(login == .enabled ? colors.green : colors.muted).frame(width: 7, height: 7)
                    Text("自启")
                }
            }.buttonStyle(TileStyle(login == .enabled ? .green : .normal, height: 30)).help("切换登录时启动 Klara")
            DropMenu("配置", height: 30) {
                Button("导入 EQ 文本…") { studio.importProfile() }.disabled(studio.busy)
                Menu("麦克风与语音文件 EQ") {
                    ForEach(presetNames.indices, id: \.self) { index in
                        Button((studio.voiceEQ == index ? "✓ " : "") + presetNames[index]) { studio.voiceEQ = index }
                    }
                }.disabled(studio.locked)
                if let url = studio.lastRecording {
                    Button("显示上一次录音") { NSWorkspace.shared.activateFileViewerSelecting([url]) }
                }
                Divider()
                Button("恢复默认调音") { studio.tuning = Tuning(); studio.voiceEQ = 0; studio.mixer.current = .builtIn(studio.mixer.playingGame ? 3 : 1) }
                    .disabled(studio.locked)
            }.frame(width: 73)
        }.buttonStyle(TileStyle(height: 30))
    }

    private func changeLogin() {
        do {
            switch SMAppService.mainApp.status {
            case .enabled: try SMAppService.mainApp.unregister()
            case .requiresApproval: SMAppService.openSystemSettingsLoginItems()
            default: try SMAppService.mainApp.register()
            }
            login = SMAppService.mainApp.status
            if login == .requiresApproval { studio.issue = "请在系统设置的“登录项与扩展”中允许 Klara。" }
        } catch { studio.issue = error.localizedDescription }
    }

    private var files: some View {
        VStack(alignment: .leading, spacing: 18) {
            Text("音频文件").font(.headline)
            HStack {
                Button("选择文件…") { studio.chooseFile() }
                if let url = studio.source {
                    Text(url.lastPathComponent).lineLimit(1).truncationMode(.middle)
                    Spacer()
                    listenButton("试听原声", url)
                } else { Text("或将音频拖入窗口").foregroundStyle(.secondary) }
            }.disabled(studio.busy)
            Picker("处理方式", selection: $studio.eqOnly) {
                Text("语音降噪 · 人声居中").tag(false)
                Text("仅均衡 · 保留立体声").tag(true)
            }.pickerStyle(.segmented).labelsHidden().disabled(studio.busy)
            if studio.eqOnly {
                Text("EQ 调音台　" + (studio.mixer.text.isEmpty ? "原声" : studio.mixer.current.name))
            } else {
                Text(["DeepFilterNet3", "RNNoise", "关闭 AI"][studio.tuning.engine] + "　降噪 \(Int((studio.tuning.strength * 100).rounded()))%　" + presetNames[studio.voiceEQ])
            }
            if let url = studio.result {
                HStack {
                    Text(url.lastPathComponent).lineLimit(1).truncationMode(.middle)
                    Spacer()
                    listenButton("试听结果", url)
                    Button("显示文件") { NSWorkspace.shared.activateFileViewerSelecting([url]) }
                }
            }
            Divider()
            HStack {
                if studio.busy {
                    ProgressView(value: studio.stats.progress)
                    Button("取消导出") { studio.stop() }.disabled(studio.status != "正在导出…")
                } else {
                    Button("返回调音台") { studio.mode = .microphone }.keyboardShortcut(.cancelAction)
                    Spacer()
                    Button("导出 WAV…") { studio.start() }.disabled(studio.source == nil).keyboardShortcut(.defaultAction)
                }
            }
        }.padding(24).frame(width: 520)
            .dropDestination(for: URL.self) { urls, _ in
                guard !studio.locked, let url = urls.first else { return false }
                studio.loadSource(url)
                return true
            }
    }

    private func listenButton(_ title: String, _ url: URL) -> some View {
        Button(studio.playing == url ? "停止试听" : title) { studio.listen(url) }
    }
}

private struct MicrophonePanel: View {
    @ObservedObject var studio: Studio
    let spacing: CGFloat
    @Environment(\.colorScheme) private var scheme
    @State private var showCalibration = false
    @State private var lastAI = 1
    private var c: Palette { Palette(scheme) }
    private var active: Bool { studio.running && studio.mode == .microphone }
    private var ai: Bool { studio.tuning.engine < 2 }
    private let effects = ["关闭（正常人声）", "尖叫压限", "对讲机", "低沉男声", "恶魔低音", "轻盈女声", "花栗鼠"]
    private let channels = ["混合 L+R", "仅左声道 L", "仅右声道 R"]

    var body: some View {
        VStack(spacing: spacing) {
            HStack(spacing: 8) {
                Text("麦克风处理引擎").font(.system(size: 14, weight: .bold))
                Text("Core Audio 48 kHz").font(.system(size: 11.5)).foregroundStyle(c.muted)
                Spacer()
                if active {
                    Button(studio.muted ? "取消静音" : "静音") { studio.muted.toggle() }
                        .keyboardShortcut("m", modifiers: [.command, .shift])
                }
                Button {
                    if active { studio.stop() } else { studio.mode = .microphone; studio.start() }
                } label: {
                    Text(active ? "停止引擎" : (studio.busy && studio.mode == .microphone ? "准备中…" : "启动引擎")).frame(width: 98)
                }.buttonStyle(TileStyle(active ? .stop : .primary, height: 30))
                    .keyboardShortcut("r", modifiers: [.command, .shift])
                    .disabled(!active && (studio.locked || studio.inputs[studio.input] == nil || (studio.monitoring && studio.outputs[studio.monitor] == nil)))
            }
            routing.disabled(studio.locked)
            meters
            c.line.frame(height: 1).padding(.vertical, spacing * 1.25)
            denoise
            c.line.frame(height: 1).padding(.vertical, spacing * 1.25)
            voice
            PresetBar(studio: studio, kind: .tone)
            GeometryReader { proxy in
                HStack(spacing: 12) {
                    tonePad.frame(width: proxy.size.width * 0.355)
                    VStack(spacing: 2) {
                        toneSlider("美化总强度", \.master)
                        Spacer(minLength: 0)
                        toneSlider("暖厚磁性", \.warmth)
                        Spacer(minLength: 0)
                        toneSlider("高音柔化", \.deEsser)
                        Spacer(minLength: 0)
                        toneSlider("人声平稳", \.compression)
                    }
                }
            }
            HStack(spacing: 8) {
                Text("趣味变声:").foregroundStyle(c.muted)
                DropMenu(effects[studio.tuning.effect]) {
                    ForEach(effects.indices, id: \.self) { i in Button(effects[i]) { studio.tuning.effect = i } }
                }.frame(width: studio.tuning.effect == 1 ? 116 : 172)
                FillSlider("程度", $studio.tuning.amount, orange: true)
                if studio.tuning.effect == 1 { FillSlider("阈值", $studio.tuning.scream, range: -32 ... -4, orange: true) }
            }.padding(.horizontal, 12).frame(height: 46).surface(c)
        }.padding(.horizontal, 14).padding(.vertical, 12).surface(c, card: true, radius: 15)
    }

    @ViewBuilder private var routing: some View {
        HStack(spacing: 6) {
            Text("输入麦:").foregroundStyle(c.muted)
            DeviceMenu(devices: studio.inputs, choice: $studio.input)
            DropMenu(channels[Int(studio.channel)]) {
                ForEach(channels.indices, id: \.self) { i in Button(channels[i]) { studio.channel = Int32(i) } }
            }.frame(width: 105)
        }
        HStack(spacing: 6) {
            Text("虚拟出:").foregroundStyle(c.muted)
            DropMenu(studio.output.isEmpty ? "仅看电平或录音" : (studio.outputs[studio.output] ?? "Klara Microphone")) {
                Button("仅看电平或录音") { studio.output = ""; studio.monitoring = false }
                Button("Klara Microphone · 虚拟麦克风（试用）") { studio.output = "@mic"; studio.monitoring = false }
                Divider()
                ForEach(studio.outputs.keys.sorted(), id: \.self) { id in
                    Button(studio.outputs[id] ?? id) { studio.output = id; studio.monitoring = false }
                }
            }.disabled(studio.monitoring).help("虚拟麦克风需要系统音频录制权限。启动后在会议软件中选择 Klara Microphone。")
            Button("刷新") { studio.refresh() }
            Button("声音面板") { NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension")!) }
        }
        HStack(spacing: 6) {
            Switch(label: "监听耳返:", value: $studio.monitoring, blue: true)
            DeviceMenu(devices: studio.outputs, choice: $studio.monitor)
        }.help("监听使用所选设备，并暂停虚拟输出。建议使用耳机。")
    }

    private var meterText: String {
        guard active else { return studio.status == "就绪" ? "引擎待机中" : studio.status }
        let elapsed = studio.stats.frames / 48000
        let state = studio.stats.sleeping ? "静音休眠" : (studio.stats.gateOpen ? "语音门已开" : "语音门已关")
        let label = studio.muted ? "已静音" : studio.status + (ai ? "　" + state : "")
        return label + String(format: "　%02lld:%02lld", elapsed / 60, elapsed % 60)
    }
    private var meters: some View {
        HStack(spacing: 14) {
            VStack(spacing: 4) {
                level(active ? studio.stats.input : 0, color: c.blue)
                if active { level(studio.stats.output, color: c.green) }
                if active && studio.virtual { level(studio.tapLevel, color: c.orange) }
            }.help("输入电平 · 输出电平 · 虚拟麦克风回读")
            VStack(alignment: .leading, spacing: 2) {
                HStack(spacing: 2) {
                    ForEach(0..<18, id: \.self) { i in
                        RoundedRectangle(cornerRadius: 2).fill(active && studio.stats.speech * 18 > Float(i) ? c.green : c.line)
                    }
                }.frame(height: 9)
                Text(meterText).font(.system(size: 11)).monospacedDigit().foregroundStyle(c.muted)
            }.frame(minWidth: 232, maxWidth: .infinity)
        }.padding(.horizontal, 9).frame(height: 38).surface(c, radius: 9)
    }
    private func level(_ value: Float, color: Color) -> some View {
        GeometryReader { proxy in
            let fraction = max(0, min(1, (20 * log10(max(0.0001, value)) + 60) / 60))
            Capsule().fill(c.muted.opacity(0.7)).overlay(alignment: .leading) {
                Capsule().fill(value > 0.95 ? .red : color).frame(width: proxy.size.width * CGFloat(fraction))
            }
        }.frame(height: active ? 4 : 1)
    }

    @ViewBuilder private var denoise: some View {
        HStack(spacing: 8) {
            Switch(label: "AI 降噪", value: Binding(get: { ai }, set: { enable in
                if ai { lastAI = studio.tuning.engine }
                studio.tuning.engine = enable ? lastAI : 2
            })).disabled(studio.locked)
            DropMenu(["DeepFilterNet3", "RNNoise", "关闭 AI"][studio.tuning.engine]) {
                Button("DeepFilterNet3") { studio.tuning.engine = 0 }
                Button("RNNoise") { studio.tuning.engine = 1 }
            }.disabled(studio.locked).help("切换 AI 引擎前请先停止处理")
            Button { showCalibration.toggle() } label: { Text("两步校准向导").frame(width: 92) }
                .buttonStyle(TileStyle(.soft)).popover(isPresented: $showCalibration) { calibration }
        }
        HStack(spacing: 10) {
            FillSlider("AI 降噪", $studio.tuning.strength)
            FillSlider("键盘过滤", $studio.tuning.gate, range: 0...0.95).help("语音门限，过高可能切掉轻声")
        }.disabled(!ai)
        HStack(spacing: 10) {
            FillSlider("输入增益", $studio.tuning.gain, range: -12...24)
            FillSlider("房间去回声", $studio.tuning.room).help("减少房间混响")
        }
    }
    private var calibration: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("两步校准向导").font(.headline)
            let s = studio.stats
            if !active || !ai {
                Text("请先开启 AI 降噪并启动麦克风引擎。")
                Text("第一步保持安静并打字 6 秒，第二步自然朗读。")
            } else {
                switch s.phase {
                case 1: Text("请保持安静并打字，剩余 \((s.keysLeft + 99) / 100) 秒")
                case 2:
                    Text(String(format: "请自然朗读，已识别 %.1f 秒语音。", s.spokenSeconds))
                    Button("结束朗读") { studio.calibrate(2) }.disabled(s.spokenSeconds < 2)
                case 3:
                    Text(String(format: "增益 %+.1f dB　降噪 %.0f%%　门限 %.0f%%　去混响 %.0f%%", s.gain, s.strength*100, s.gate*100, s.room*100))
                    Button("应用建议") { studio.useCalibration(); showCalibration = false }
                default: Button("开始校准 · 先打字 6 秒，再朗读") { studio.calibrate(1) }
                }
                if s.phase != 0 { Button("取消校准") { studio.calibrate(0); showCalibration = false } }
            }
        }.fixedSize().padding(18)
    }

    private var voice: some View {
        HStack(spacing: 4) {
            Switch(label: "专业人声美化", value: $studio.tuning.voice).padding(.trailing, 4)
            ForEach(Tone.choices.indices, id: \.self) { i in
                let preset = Tone.choices[i]
                Button {
                    studio.tuning.tone = preset.1
                    studio.tuning.voice = true
                } label: {
                    Text(preset.0).minimumScaleFactor(0.85).frame(maxWidth: i == 0 ? 50 : .infinity)
                }
                    .buttonStyle(TileStyle(studio.tuning.voice && studio.tuning.tone == preset.1 ? .soft : .normal))
            }
        }
    }
    private func toneSlider(_ title: String, _ key: WritableKeyPath<Tone, Float>) -> some View {
        FillSlider(title, Binding(get: { studio.tuning.tone[keyPath: key] }, set: { value in
            studio.tuning.tone.move(key, to: value)
            if !studio.tuning.voice { studio.tuning.voice = true }
        }))
    }
    private var tonePad: some View {
        GeometryReader { proxy in
            let width = proxy.size.width / 2
            let height = proxy.size.height / 2
            let dx = max(1, width - 10)
            let dy = max(1, height - 22)
            ZStack {
                Rectangle().fill(c.line).frame(width: dx*2, height: 1)
                Rectangle().fill(c.line).frame(width: 1, height: dy*2)
                Text("混响空间").position(x: width, y: 12)
                Text("贴耳干声").position(x: width, y: height*2 - 12)
                Text("暖厚").position(x: 19, y: height - 10)
                Text("清亮").position(x: width*2 - 19, y: height - 10)
                Circle().fill(c.orange).frame(width: 12, height: 12).overlay(Circle().stroke(.white, lineWidth: 2))
                    .background(Circle().fill(c.orange.opacity(0.24)).frame(width: 25, height: 25))
                    .background(Circle().fill(c.orange.opacity(0.1)).frame(width: 46, height: 46))
                    .position(x: width + dx * CGFloat(studio.tuning.tone.color), y: height - dy * CGFloat(studio.tuning.tone.space))
            }.font(.system(size: 11)).foregroundStyle(c.muted).contentShape(Rectangle())
                .gesture(DragGesture(minimumDistance: 0).onChanged { e in
                    var tone = studio.tuning.tone
                    tone.color = Float(max(-1, min(1, (e.location.x - width) / dx)))
                    tone.space = Float(max(-1, min(1, (height - e.location.y) / dy)))
                    if tone.master == 0 { tone.master = 0.5 }
                    tone.couple()
                    studio.tuning.tone = tone
                    if !studio.tuning.voice { studio.tuning.voice = true }
                })
        }.clipped().surface(c, radius: 11)
    }
}
