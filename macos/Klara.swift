import AppKit
import AVFoundation
import SwiftUI
import UniformTypeIdentifiers

enum Mode { case microphone, file, playback }

struct Tuning: Codable {
    var engine = 1
    var strength: Float = 0.88
    var gate: Float = 0.20
    var room: Float = 0
    var gain: Float = 0
    var voice = false
    var tone = Tone()
    var effect = 0
    var amount: Float = 0.70
    var scream: Float = -16

    func options(stereo: Bool, muted: Bool = false) -> KLSettings {
        KLSettings(mode: stereo ? 3 : Int32(engine), strength: strength, gate: gate,
                   room: room, gain: gain, voice: voice, headset: tone.headset, color: tone.color,
                   space: tone.space, warmth: tone.warmth, deEsser: tone.deEsser, compression: tone.compression,
                   effect: Int32(effect), amount: amount, scream: scream, muted: muted)
    }
}

let presets = ["", "Normal", "Normal_Beat", "Game_Balanced", "Game_Footstep", "Game_APEX", "Game_Overwatch"]
let presetNames = ["平直原声", "日常聆听", "低频节奏", "游戏均衡", "脚步增强", "Apex 英雄", "守望先锋"]

struct Message: LocalizedError {
    let errorDescription: String?
    init(_ message: String) { errorDescription = message }
}

func profile(_ id: Int) throws -> String {
    if id == 0 { return "" }
    guard presets.indices.contains(id),
          let url = Bundle.main.url(forResource: "Klara_" + presets[id], withExtension: "txt", subdirectory: "eq_profiles")
    else { throw Message("找不到均衡器预设") }
    return try String(contentsOf: url, encoding: .utf8)
}

// Keep the previous file intact until the encoder has successfully finalized the WAV header.
struct Export {
    let destination: URL
    let temporary: URL
    let allowReplacement: Bool

    init(_ url: URL, source: URL? = nil, allowReplacement: Bool = false) throws {
        if let source, source.resolvingSymlinksInPath() == url.resolvingSymlinksInPath() {
            throw Message("请另选文件名，保留原录音。")
        }
        destination = url
        self.allowReplacement = allowReplacement
        temporary = url.deletingLastPathComponent().appendingPathComponent(".klara-" + UUID().uuidString + ".wav")
    }

    func finish() throws {
        let flags = allowReplacement ? 0 : UInt32(RENAME_EXCL)
        if renamex_np(temporary.path, destination.path, flags) != 0 {
            if errno == EEXIST { throw Message("目标文件已经存在，请换一个文件名。") }
            throw Message("无法保存 WAV 文件。请检查目录权限和磁盘空间。")
        }
    }
    func discard() { try? FileManager.default.removeItem(at: temporary) }
}

func render(_ processor: KLProcessor, from source: URL, to output: Export) throws {
    defer { output.discard() }
    try processor.render(source, to: output.temporary)
    try output.finish()
}

@main
struct Entry {
    @MainActor static func main() {
        let args = Array(CommandLine.arguments.dropFirst())
        guard let command = args.first, ["--render", "--devices"].contains(command) else {
            KlaraApp.main()
            return
        }
        if command == "--devices" {
            print("输入", KLStream.devices(true).values.sorted())
            print("输出", KLStream.devices(false).values.sorted())
            print("麦克风授权状态", AVCaptureDevice.authorizationStatus(for: .audio).rawValue)
            return
        }
        do {
            guard args.count >= 3, args.count <= 9 else {
                throw Message("--render 输入文件 输出.wav [df|rn|voice|eq] [强度] [门限] [去混响] [EQ 0–6] [变声 0–6]")
            }
            let source = URL(fileURLWithPath: args[1])
            let destination = URL(fileURLWithPath: args[2])
            guard destination.pathExtension.lowercased() == "wav", !FileManager.default.fileExists(atPath: destination.path)
            else { throw Message("请指定新的 WAV 文件。") }
            var params = Tuning()
            let engine = args.count > 3 ? args[3] : "rn"
            guard let mode = ["df", "rn", "voice", "eq"].firstIndex(of: engine) else { throw Message("引擎选项无效") }
            params.engine = mode
            func number(_ index: Int, _ fallback: Float, max: Float = 1) throws -> Float {
                guard args.indices.contains(index) else { return fallback }
                guard let value = Float(args[index]), (0...max).contains(value), max <= 1 || value.rounded() == value
                else { throw Message("参数无效 " + args[index]) }
                return value
            }
            params.strength = try number(4, params.strength)
            params.gate = try number(5, params.gate, max: 0.95)
            params.room = try number(6, params.room)
            let eq = Int(try number(7, 0, max: 6))
            params.effect = Int(try number(8, 0, max: 6))
            let processor = KLProcessor()
            let start = ProcessInfo.processInfo.systemUptime
            try processor.prepare(params.options(stereo: mode == 3), profile: profile(eq))
            let ready = ProcessInfo.processInfo.systemUptime
            try render(processor, from: source, to: Export(destination, source: source))
            let stats = processor.stats()
            let elapsed = ProcessInfo.processInfo.systemUptime - ready
            print("engine=\(engine) df=\(stats.deep) init=\(ready-start) render=\(elapsed) frames=\(stats.frames)")
        } catch {
            FileHandle.standardError.write(Data((error.localizedDescription + "\n").utf8))
            exit(1)
        }
    }
}

@MainActor final class Studio: ObservableObject {
    @Published var mode: Mode = .microphone {
        didSet {
            if mode != oldValue {
                stopPlaying()
                status = mode == .file && source != nil ? "已选择音频" : "就绪"
            }
        }
    }
    @Published var tuning: Tuning = {
        let saved = UserDefaults.standard.data(forKey: "tuning") ?? Data()
        return (try? JSONDecoder().decode(Tuning.self, from: saved)) ?? Tuning()
    }() {
        didSet {
            UserDefaults.standard.set(try? JSONEncoder().encode(tuning), forKey: "tuning")
            apply()
        }
    }
    @Published var inputs = KLStream.devices(true)
    @Published var outputs = KLStream.devices(false)
    @Published var input = KLStream.defaultDevice(true)
    @Published var output = ""
    @Published var speaker = KLStream.defaultDevice(false)
    @Published var voiceEQ = 0
    @Published var channel: Int32 = 0
    @Published var monitor = KLStream.defaultDevice(false)
    @Published var monitoring = false
    @Published var mixer = Mixer.restored() {
        didSet {
            UserDefaults.standard.set(try? JSONEncoder().encode(mixer), forKey: "mixer")
            response = KLAnalysis(text: mixer.text).response.map(\.doubleValue)
            if running && mode == .playback { processor?.updateProfile(mixer.text) }
        }
    }
    private(set) lazy var response = KLAnalysis(text: mixer.text).response.map(\.doubleValue)
    @Published var eqOnly = false
    @Published var source: URL?
    @Published var result: URL?
    @Published var lastRecording: URL?
    @Published var playing: URL?
    @Published var running = false
    @Published var busy = false
    @Published var muted = false { didSet { apply() } }
    @Published var stats = KLStats()
    @Published var tapLevel: Float = 0
    @Published var issue: String?
    @Published var status = "就绪"
    private var stream: KLStream?
    private var processor: KLProcessor?
    private var recording: Export?
    private var player: AVAudioPlayer?
    private var timer: Timer?
    private var previousFrames: Int64 = 0
    private var stalled = 0
    private var missingTap = 0

    var stereo: Bool { mode == .playback || (mode == .file && eqOnly) }
    var locked: Bool { running || busy }
    var virtual: Bool { mode == .microphone && !monitoring && output == "@mic" }
    var recordingNow: Bool { recording != nil }

    func detectGame() {
        let found = NSWorkspace.shared.runningApplications.contains { app in
            guard let id = app.bundleIdentifier else { return false }
            return mixer.games[id] != nil && !app.isTerminated
        }
        if found != mixer.detected { mixer.detected = found }
    }

    func addGame() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.applicationBundle]
        panel.directoryURL = URL(fileURLWithPath: "/Applications")
        guard panel.runModal() == .OK, let url = panel.url, let id = Bundle(url: url)?.bundleIdentifier else { return }
        mixer.games[id] = url.deletingPathExtension().lastPathComponent
        detectGame()
    }

    func refresh() {
        inputs = KLStream.devices(true)
        outputs = KLStream.devices(false)
        if inputs[input] == nil { input = KLStream.defaultDevice(true) }
        if outputs[speaker] == nil { speaker = KLStream.defaultDevice(false) }
        if outputs[monitor] == nil { monitor = KLStream.defaultDevice(false) }
        if output != "@mic" && outputs[output] == nil { output = "" }
    }

    func loadSource(_ url: URL) {
        guard !locked else { return }
        stopPlaying()
        mode = .file
        source = url
        result = nil
        status = "已选择音频"
    }

    func chooseFile() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.audio]
        if panel.runModal() == .OK, let url = panel.url { loadSource(url) }
    }

    func importProfile() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.plainText]
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do { try readProfile(url, saved: false) } catch { issue = error.localizedDescription }
    }

    func readProfile(_ url: URL, saved: Bool) throws {
        guard (try url.resourceValues(forKeys: [.fileSizeKey]).fileSize ?? 0) < 262144 else {
            throw Message("均衡器文件过大。")
        }
        let text = try String(contentsOf: url, encoding: .utf8)
        let eq = Equalizer(name: url.deletingPathExtension().lastPathComponent, text: text, saved: saved)
        guard !eq.bands.isEmpty || eq.preamp != 0 else { throw Message("均衡器文件中没有可用的滤波器或增益。") }
        if mixer.mode == .off { mixer.mode = .normal }
        mixer.current = eq
    }

    func stopPlaying() {
        player?.stop()
        player = nil
        playing = nil
    }

    func listen(_ url: URL) {
        let toggled = playing == url
        stopPlaying()
        guard !toggled else { return }
        do {
            let audio = try AVAudioPlayer(contentsOf: url)
            guard audio.play() else { throw Message("无法播放此音频。") }
            player = audio
            playing = url
            Task { [weak self, weak audio] in
                while let audio, audio.isPlaying { try? await Task.sleep(for: .milliseconds(200)) }
                if let audio, self?.player === audio { self?.stopPlaying() }
            }
        } catch { issue = error.localizedDescription }
    }

    func apply() {
        if running { processor?.apply(tuning.options(stereo: stereo, muted: muted)) }
    }

    func calibrate(_ action: Int32) { processor?.calibrate(action) }
    func useCalibration() {
        tuning.gain = stats.gain
        tuning.strength = stats.strength
        tuning.gate = stats.gate
        tuning.room = stats.room
        calibrate(0)
    }

    func start(record: Bool = false) {
        guard !locked else { return }
        stopPlaying()
        let fileMode = mode == .file
        let inputID = input
        let outputID = mode == .playback ? speaker : (monitoring ? monitor : output)
        let inputChannel = channel
        if fileMode && source == nil { return }
        if !fileMode && !stereo && !outputID.isEmpty && inputID == outputID {
            issue = "输入和输出指向同一音频设备。请选择独立的输入或输出，避免回授。"
            return
        }
        let destination: Export?
        do {
            if fileMode || record {
                let panel = NSSavePanel()
                panel.allowedContentTypes = [.wav]
                let base = fileMode ? (source?.deletingPathExtension().lastPathComponent ?? "音频") : "Klara 录音"
                panel.nameFieldStringValue = base + (stereo ? "-均衡.wav" : "-降噪.wav")
                guard panel.runModal() == .OK, let url = panel.url else { return }
                destination = try Export(url, source: fileMode ? source : nil,
                                         allowReplacement: FileManager.default.fileExists(atPath: url.path))
            } else { destination = nil }
            let eq = try stereo ? mixer.text : profile(voiceEQ)
            let options = tuning.options(stereo: stereo)
            busy = true
            muted = false
            stats = KLStats()
            if fileMode { result = nil }
            status = "正在准备音频引擎…"
            Task { [self] in
                do {
                    if mode == .microphone, !(await AVCaptureDevice.requestAccess(for: .audio)) {
                        throw Message("请在系统设置的“隐私与安全性 → 麦克风”中允许 Klara。")
                    }
                    let dsp = try await Task.detached(priority: .userInitiated) {
                        let p = KLProcessor()
                        try p.prepare(options, profile: eq)
                        return p
                    }.value
                    processor = dsp
                    previousFrames = 0
                    stalled = 0
                    missingTap = 0
                    timer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { [weak self] _ in
                        Task { @MainActor in self?.update() }
                    }
                    if fileMode, let source, let destination {
                        status = "正在导出…"
                        try await Task.detached(priority: .userInitiated) {
                            try render(dsp, from: source, to: destination)
                        }.value
                        result = destination.destination
                        status = "已导出 WAV"
                        reset()
                    } else {
                        let route = try await Task.detached(priority: .userInitiated) {
                            let route = KLStream()
                            route.inputChannel = inputChannel
                            do {
                                try route.start(dsp, input: inputID, output: outputID, recording: destination?.temporary)
                            } catch {
                                _ = route.stop()
                                throw error
                            }
                            return route
                        }.value
                        stream = route
                        recording = destination
                        running = true
                        apply()
                        if mode == .playback && eq != mixer.text { dsp.updateProfile(mixer.text) }
                        busy = false
                        status = record ? "正在录音" : "正在处理"
                    }
                } catch {
                    destination?.discard()
                    reset()
                    if (error as NSError).code != NSUserCancelledError { issue = error.localizedDescription }
                    status = "就绪"
                }
            }
        } catch { issue = error.localizedDescription }
    }

    private func update() {
        guard let processor else { return }
        stats = processor.stats()
        guard let stream, running else { return }
        tapLevel = stream.monitorPeak()
        stalled = stats.frames == previousFrames ? stalled + 1 : 0
        previousFrames = stats.frames
        if virtual && stats.output > 0.01 && tapLevel < 0.00001 { missingTap += 1 }
        if tapLevel > 0.00001 { missingTap = 0 }
        let failure = stream.failure()
        if failure != 0 || stalled > 30 || missingTap > 20 {
            stop()
            issue = missingTap > 20 ? "虚拟麦克风没有收到信号。请允许 Klara 录制系统音频，然后重启应用。" :
                "音频流中断，请刷新设备并检查权限。错误码 \(failure)"
        } else if stream.overruns() > 0 { status = "已丢弃 \(stream.overruns()) 帧" }
    }

    func stop() {
        if busy { processor?.cancel(); return }
        guard let stream else { return }
        let rc = stream.stop()
        status = "已停止"
        if let recording {
            do {
                guard rc == 0 && (processor?.stats().frames ?? 0) > 0 else { throw Message("录音写入失败或没有采集到声音。") }
                try recording.finish()
                lastRecording = recording.destination
                status = "录音已保存"
            } catch { issue = error.localizedDescription }
            recording.discard()
        }
        reset()
    }

    private func reset() {
        timer?.invalidate()
        timer = nil
        stream = nil
        processor = nil
        recording = nil
        running = false
        busy = false
        muted = false
        stats = KLStats()
        tapLevel = 0
    }
}
