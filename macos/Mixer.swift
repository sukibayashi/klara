import AppKit
import SwiftUI

struct Tone: Codable, Equatable {
    var color: Float = -0.35
    var space: Float = -0.25
    var warmth: Float = 0.35
    var deEsser: Float = 0.45
    var compression: Float = 0.40
    var master: Float = 0.89
    var headset = false

    static let choices: [(String, Tone)] = [
        ("原声", Tone(color: 0, space: -0.50, warmth: 0, deEsser: 0, compression: 0, master: 0)),
        ("磁性电台", Tone(color: -0.35, space: -0.55, warmth: 0.45, deEsser: 0.45, compression: 0.55, master: 1)),
        ("唱见棚感", Tone(color: 0.25, space: 0.42, warmth: 0.25, deEsser: 0.40, compression: 0.45, master: 0.81)),
        ("清晰报点", Tone(color: 0.35, space: -0.50, warmth: 0.15, deEsser: 0.40, compression: 0.45, master: 0.74)),
        ("模拟耳麦", Tone(color: 0.42, space: -0.75, warmth: 0.06, deEsser: 0.50, compression: 0.65, master: 0.90, headset: true))
    ]

    // Same two-way mapping as the Windows voice pad and polish sliders.
    mutating func couple() {
        warmth = (0.36 - 0.34 * color) * master
        deEsser = (0.46 + 0.30 * color) * master
        compression = (0.46 - 0.24 * space + 0.08 * abs(color)) * master
    }

    mutating func move(_ key: WritableKeyPath<Tone, Float>, to value: Float) {
        self[keyPath: key] = value
        if key == \.master { couple(); return }
        master = min(1, (warmth + deEsser + compression) / 1.35)
        let k = max(0.35, master)
        if key == \.compression {
            space = max(-1, min(1, (0.46 + 0.08 * abs(color) - compression / k) / 0.24))
        } else {
            color = max(-1, min(1, ((deEsser - warmth) / k - 0.10) / 0.64))
        }
    }
}

struct Band: Identifiable, Codable, Equatable {
    var id = UUID()
    var kind = "PK"
    var frequency = 1000.0
    var gain = 0.0
    var quality = 1.0
}

struct Equalizer: Codable, Equatable {
    var name: String
    var saved = false
    var preamp: Double
    var bands: [Band]

    init(name: String, text: String, saved: Bool = false) {
        let analysis = KLAnalysis(text: text)
        self.name = name
        self.saved = saved
        preamp = analysis.preamp
        bands = analysis.filters.map { Band(kind: $0.kind, frequency: $0.frequency, gain: $0.gain, quality: $0.quality) }
    }

    static func builtIn(_ index: Int) -> Equalizer {
        Equalizer(name: "Klara_" + presets[index], text: (try? profile(index)) ?? "")
    }

    var text: String {
        var text = "Preamp: \(preamp) dB\n"
        for (i, band) in bands.enumerated() {
            text += "Filter \(i+1): ON \(band.kind) Fc \(band.frequency) Hz Gain \(band.gain) dB Q \(band.quality)\n"
        }
        return text
    }

    var active: Bool {
        abs(preamp) > 0.0001 || bands.contains { abs($0.gain) > 0.0001 || !["PK", "LS", "HS"].contains($0.kind) }
    }

    mutating func flatten() {
        preamp = 0
        for i in bands.indices {
            bands[i].gain = 0
            if !["PK", "LS", "HS"].contains(bands[i].kind) { bands[i].kind = "PK" }
        }
    }
}

struct Mixer: Codable {
    enum Selection: String, CaseIterable, Codable {
        case off = "关闭 EQ (原声)", automatic = "自动检测游戏", normal = "强制一般 EQ", game = "强制游戏 EQ"
    }
    var mode: Selection = .automatic
    var normal = Equalizer.builtIn(1)
    var game = Equalizer.builtIn(3)
    var games: [String: String] = [:]
    var detected = false
    var playingGame: Bool { mode == .game || (mode == .automatic && detected) }
    var current: Equalizer {
        get { playingGame ? game : normal }
        set {
            if playingGame { game = newValue } else { normal = newValue }
        }
    }
    var text: String { mode == .off || !current.active ? "" : current.text }

    static func restored() -> Mixer {
        let saved = UserDefaults.standard.data(forKey: "mixer") ?? Data()
        var mixer = (try? JSONDecoder().decode(Mixer.self, from: saved)) ?? Mixer()
        mixer.detected = false
        return mixer
    }
}

// Each user preset is an independent file. Built-ins always live in the read-only app bundle.
struct PresetBar: View {
    enum Kind: String { case eq = "EQ", tone = "人声" }
    @ObservedObject var studio: Studio
    let kind: Kind
    @State private var names: [String] = []
    @State private var voiceName = ""
    @State private var draft = ""
    @State private var naming = false
    @State private var deleting = false
    @State private var newPreset = false
    @Environment(\.colorScheme) var scheme
    private var colors: Palette { Palette(scheme) }
    private var eq: Bool { kind == .eq }
    private var folder: URL { URL.applicationSupportDirectory.appending(path: "Klara/" + kind.rawValue, directoryHint: .isDirectory) }
    private var suffix: String { eq ? "txt" : "json" }
    private var selected: String { eq ? studio.mixer.current.name : voiceName }
    private var canSave: Bool { names.contains(selected) && (!eq || studio.mixer.current.saved) }

    var body: some View {
        HStack(spacing: 5) {
            Text(eq ? "预设:" : "自定义:").foregroundStyle(colors.muted)
            DropMenu(selected.isEmpty ? "未命名自定义 *" : selected) {
                if eq {
                    ForEach(1..<presets.count, id: \.self) { index in
                        Button("Klara_" + presets[index]) { studio.mixer.current = .builtIn(index) }
                    }
                    Divider()
                    Button("导入 EQ 文本…") { studio.importProfile() }
                } else {
                    Button("未命名自定义") { voiceName = "" }
                }
                Divider()
                ForEach(names, id: \.self) { name in Button(name) { load(name) } }
            }
            if eq {
                Button("智能调音") {
                    let peak = studio.response.max() ?? 0
                    studio.mixer.current.preamp = max(-30, min(0, floor((-peak - 0.3) * 10) / 10))
                }.buttonStyle(TileStyle(.soft)).help("调整总增益，使峰值留出 0.3 dB 余量")
            }
            Button("+新建") { prompt(fresh: true) }
            Button("保存") { if canSave { save(selected, replace: true) } else { prompt(fresh: false) } }
            Button("另存") { prompt(fresh: false) }
            Button("删除") { deleting = true }.disabled(!canSave)
            Button("目录") {
                do { try createFolder(); NSWorkspace.shared.open(folder) }
                catch { studio.issue = error.localizedDescription }
            }
        }
        .onAppear { refresh() }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in refresh() }
        .alert(newPreset ? "新建预设" : "另存预设", isPresented: $naming) {
            TextField("预设名称", text: $draft)
            Button("取消", role: .cancel) {}
            Button("保存") { save(draft.trimmingCharacters(in: .whitespacesAndNewlines), replace: false) }
        }
        .alert("将“\(selected)”移到废纸篓？", isPresented: $deleting) {
            Button("取消", role: .cancel) {}
            Button("删除", role: .destructive) {
                do {
                    try FileManager.default.trashItem(at: try file(selected), resultingItemURL: nil)
                    if eq { studio.mixer.current = .builtIn(studio.mixer.playingGame ? 3 : 1) }
                    else { voiceName = "" }
                    refresh()
                } catch { studio.issue = error.localizedDescription }
            }
        }
    }

    private func file(_ name: String) throws -> URL {
        guard !name.isEmpty, !name.hasPrefix("."), !name.contains("/"), !name.contains(":"), name.count <= 64 else {
            throw Message("请使用 1 到 64 个字符的预设名，避免斜杠、冒号和开头的点。")
        }
        return folder.appendingPathComponent(name).appendingPathExtension(suffix)
    }
    private func createFolder() throws {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
    }
    private func refresh() {
        let urls = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil, options: .skipsHiddenFiles)) ?? []
        names = urls.filter { $0.pathExtension == suffix }.map { $0.deletingPathExtension().lastPathComponent }.sorted()
    }
    private func prompt(fresh: Bool) {
        draft = ""
        newPreset = fresh
        naming = true
    }
    private func save(_ name: String, replace: Bool) {
        do {
            let url = try file(name)
            try createFolder()
            var equalizer = studio.mixer.current
            var tone = studio.tuning.tone
            if newPreset && !replace {
                equalizer = .builtIn(1)
                equalizer.flatten()
                tone = Tone(color: 0, space: -0.3, warmth: 0.2, deEsser: 0.3, compression: 0.25, master: 0.5)
            }
            if eq && equalizer.bands.isEmpty && equalizer.preamp == 0 { equalizer.bands.append(Band()) }
            let data = try eq ? Data(equalizer.text.utf8) : JSONEncoder().encode(tone)
            try data.write(to: url, options: replace ? .atomic : .withoutOverwriting)
            if eq {
                equalizer.name = name
                equalizer.saved = true
                studio.mixer.current = equalizer
            } else {
                voiceName = name
                studio.tuning.tone = tone
                studio.tuning.voice = true
            }
            refresh()
        } catch { studio.issue = error.localizedDescription }
    }
    private func load(_ name: String) {
        do {
            let url = try file(name)
            if eq { try studio.readProfile(url, saved: true) }
            else {
                let tone = try JSONDecoder().decode(Tone.self, from: Data(contentsOf: url))
                guard (-1...1).contains(tone.color), (-1...1).contains(tone.space),
                      [tone.warmth, tone.compression, tone.deEsser, tone.master].allSatisfy({ (0...1).contains($0) })
                else { throw Message("人声参数超出范围。") }
                studio.tuning.tone = tone
                studio.tuning.voice = true
                voiceName = name
            }
        } catch { studio.issue = error.localizedDescription }
    }
}
