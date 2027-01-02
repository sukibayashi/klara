import Foundation
import SwiftUI
import AppKit
import CoreAudio
import UniformTypeIdentifiers

struct KlaraEqBand: Identifiable, Hashable {
    let id: Int
    var freqHz: Double
    var gainDb: Double
    var q: Double
}

struct KlaraEqPreset: Identifiable, Hashable {
    let id: String
    let name: String
    let rawText: String
    var preampDb: Double
    var bands: [KlaraEqBand]
}

@Observable
final class KlaraStore {
    static let officialOrder = [
        "Klara_Normal", "Klara_Normal_Beat", "Klara_Game_Balanced",
        "Klara_Game_Footstep", "Klara_Game_APEX", "Klara_Game_Overwatch"
    ]

    var lang: KlaraLang = KlaraLang.detectSystemDefault()
    var darkTheme: Bool = false

    // System EQ
    var eqMode: Int = 2 // 0=Off, 1=Auto, 2=Normal, 3=Game
    var systemEqActive: Bool = false
    var systemEqStatusMsg: String = ""
    var presets: [KlaraEqPreset] = []
    var selectedPresetID: String = "Klara_Normal"
    var preampDb: Double = 0.0
    var bands: [KlaraEqBand] = []
    var curveDb: [Double] = [Double](repeating: 0, count: 96)

    // Core Audio Devices
    var outputDevices: [KlaraAudioDevice] = []
    var inputDevices: [KlaraAudioDevice] = []
    var virtualDevices: [KlaraAudioDevice] = []
    var selectedOutputID: AudioDeviceID = 0
    var selectedInputID: AudioDeviceID = 0
    var systemVolume: Float = 0.65
    var micMuted: Bool = false

    // Mic Studio + AI Denoise
    var micRunning: Bool = false
    var sidetoneEnabled: Bool = false
    var aiDenoiseEnabled: Bool = true
    var aiEngine: Int = 2 // 0=DeepFilterNet3, 1=RNNoise, 2=KlaraHybrid
    var aiStrength: Double = 0.55
    var keyGate: Double = 0.50
    var inputGainDb: Double = 0.0
    var dereverbAmount: Double = 0.30

    // Inline A/B Audition + 4s Noise Learner
    var isRecordingAudition: Bool = false
    var isPlayingAudition: Bool = false
    var auditionBypass: Bool = false
    var hasAuditionClip: Bool = false
    var auditionDurationSec: Double = 0.0
    var isSamplingNoise: Bool = false
    var noiseSampleProgress: Double = 0.0
    var noiseProfileHas: Bool = false
    var noiseProfileActive: Bool = false
    var noiseFloorDb: Float = -72.0
    var noiseDomHz: Float = 0.0

    // Voice Studio (Bidirectional 2D Pad <-> 4 Sliders!)
    var voiceFxEnabled: Bool = true
    var voicePresetIdx: Int = 3
    var colorX: Double = 0.35
    var colorY: Double = -0.50
    var masterPolish: Double = 0.72
    var warmthAmount: Double = 0.15
    var deEsserAmount: Double = 0.40
    var compAmount: Double = 0.45
    var funVoiceMode: Int = 0
    var funVoiceAmount: Double = 0.70

    // Telemetry
    var outputPeak: Float = 0.0
    var vadProb: Float = 0.0
    var gateOpen: Bool = false
    var wavTestNotice: String = ""

    let eqEngine = KlaraSystemEqEngine()
    let micEngine = KlaraMicEngine()
    private var telTimer: Timer?

    init() {
        loadBundledPresets()
        refreshDevices()
        selectPreset(id: presets.first?.id ?? "Klara_Normal")
        pushMicConfig()
        startTelemetryTimer()
    }

    func L(_ zh: String, _ en: String) -> String {
        KlaraL10n.tr(lang, zh, en)
    }

    var isDeepFilterAvailable: Bool { micEngine.isDeepFilterAvailable }

    func refreshDevices() {
        let all = KlaraCoreAudioHelper.listDevices()
        outputDevices = all.filter { $0.isOutput && !$0.isVirtual }
        inputDevices = all.filter { $0.isInput && !$0.isVirtual }
        virtualDevices = all.filter { $0.isOutput && $0.isVirtual }

        let defOut = KlaraCoreAudioHelper.defaultDeviceID(output: true)
        selectedOutputID = outputDevices.first(where: { $0.id == defOut })?.id ?? outputDevices.first?.id ?? 0
        let defIn = KlaraCoreAudioHelper.defaultDeviceID(output: false)
        selectedInputID = inputDevices.first(where: { $0.id == defIn })?.id ?? inputDevices.first?.id ?? 0

        if selectedOutputID != 0 {
            systemVolume = KlaraCoreAudioHelper.getOutputVolume(selectedOutputID)
        }
        if selectedInputID != 0 {
            micMuted = KlaraCoreAudioHelper.getMicMuted(selectedInputID)
        }
    }

    func switchOutputDevice(_ devID: AudioDeviceID) {
        selectedOutputID = devID
        KlaraCoreAudioHelper.setDefaultOutputDevice(devID)
        systemVolume = KlaraCoreAudioHelper.getOutputVolume(devID)
        if systemEqActive, let dev = outputDevices.first(where: { $0.id == devID }) {
            _ = eqEngine.start(outputDeviceUID: dev.uid)
        }
    }

    func updateSystemVolume(_ vol: Float, playPop: Bool = false) {
        systemVolume = vol
        if selectedOutputID != 0 {
            KlaraCoreAudioHelper.setOutputVolume(selectedOutputID, volume: vol)
        }
        if playPop { micEngine.playCue(0) }
    }

    func toggleMicMute() {
        micMuted.toggle()
        if selectedInputID != 0 {
            KlaraCoreAudioHelper.setMicMuted(selectedInputID, muted: micMuted)
        }
        micEngine.playCue(micMuted ? 2 : 1)
    }

    func toggleSystemEq() {
        if systemEqActive {
            eqEngine.stop()
            systemEqActive = false
            systemEqStatusMsg = ""
        } else {
            guard let dev = outputDevices.first(where: { $0.id == selectedOutputID }) else { return }
            applyCurrentEqToEngine()
            if let err = eqEngine.start(outputDeviceUID: dev.uid) {
                systemEqStatusMsg = err
                systemEqActive = false
            } else {
                systemEqStatusMsg = ""
                systemEqActive = true
            }
        }
    }

    func loadBundledPresets() {
        var found: [KlaraEqPreset] = []
        let bundleURL = Bundle.main.resourceURL?.appendingPathComponent("eq_profiles")
        let fallbackURL = URL(fileURLWithPath: FileManager.default.currentDirectoryPath).appendingPathComponent("eq_profiles")
        let dir = (bundleURL != nil && FileManager.default.fileExists(atPath: bundleURL!.path)) ? bundleURL! : fallbackURL

        if let files = try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil) {
            for u in files where u.pathExtension.lowercased() == "txt" {
                let stem = u.deletingPathExtension().lastPathComponent
                if let text = try? String(contentsOf: u, encoding: .utf8) {
                    found.append(parsePreset(stem: stem, text: text))
                }
            }
        }

        if found.isEmpty {
            found.append(KlaraEqPreset(
                id: "Klara_Normal", name: "Klara_Normal",
                rawText: "Preamp: 0.0 dB\nFilter 1: ON PK Fc 75 Hz Gain 0.0 dB Q 1.00\n",
                preampDb: 0.0,
                bands: [
                    KlaraEqBand(id: 0, freqHz: 75, gainDb: 0, q: 1.0),
                    KlaraEqBand(id: 1, freqHz: 230, gainDb: 0, q: 1.0),
                    KlaraEqBand(id: 2, freqHz: 920, gainDb: 0, q: 1.0),
                    KlaraEqBand(id: 3, freqHz: 2850, gainDb: 0, q: 1.0),
                    KlaraEqBand(id: 4, freqHz: 5750, gainDb: 0, q: 1.0),
                    KlaraEqBand(id: 5, freqHz: 12500, gainDb: 0, q: 1.0),
                ]
            ))
        }

        presets = found.sorted { a, b in
            let ia = Self.officialOrder.firstIndex(of: a.id) ?? 999
            let ib = Self.officialOrder.firstIndex(of: b.id) ?? 999
            return ia != ib ? ia < ib : a.id.localizedCaseInsensitiveCompare(b.id) == .orderedAscending
        }
    }

    private func parsePreset(stem: String, text: String) -> KlaraEqPreset {
        var pre = 0.0
        var bds: [KlaraEqBand] = []
        for rawLine in text.components(separatedBy: .newlines) {
            let line = rawLine.components(separatedBy: "#").first?.trimmingCharacters(in: .whitespaces) ?? ""
            if line.isEmpty { continue }
            if line.uppercased().hasPrefix("PREAMP:") {
                let toks = line.dropFirst(7).split(separator: " ")
                if let first = toks.first, let v = Double(first) { pre = v }
            } else if line.uppercased().hasPrefix("FILTER") {
                let parts = line.split(separator: " ").map(String.init)
                var fc = 1000.0, gain = 0.0, q = 1.41
                for idx in 0..<parts.count {
                    let u = parts[idx].uppercased()
                    if u == "FC", idx + 1 < parts.count, let v = Double(parts[idx + 1]) { fc = v }
                    if u == "GAIN", idx + 1 < parts.count, let v = Double(parts[idx + 1]) { gain = v }
                    if u == "Q", idx + 1 < parts.count, let v = Double(parts[idx + 1]) { q = v }
                }
                bds.append(KlaraEqBand(id: bds.count, freqHz: fc, gainDb: gain, q: q))
            }
        }
        return KlaraEqPreset(id: stem, name: stem, rawText: text, preampDb: pre, bands: bds)
    }

    func selectPreset(id: String) {
        selectedPresetID = id
        if let p = presets.first(where: { $0.id == id }) {
            preampDb = p.preampDb
            bands = p.bands
        }
        applyCurrentEqToEngine()
    }

    func serializeCurrentEqText() -> String {
        if eqMode == 0 { return "Bypass: ON\n" }
        var lines = [String(format: "Preamp: %.1f dB", preampDb)]
        for (i, b) in bands.enumerated() {
            lines.append(String(format: "Filter %d: ON PK Fc %.0f Hz Gain %.1f dB Q %.2f", i + 1, b.freqHz, b.gainDb, b.q))
        }
        return lines.joined(separator: "\n") + "\n"
    }

    func applyCurrentEqToEngine() {
        let txt = serializeCurrentEqText()
        eqEngine.applyEqText(txt)
        recomputeEqCurve(txt)
    }

    func recomputeEqCurve(_ txt: String) {
        let count = 96
        var freqs = [Double](repeating: 0, count: count)
        let logMin = log10(20.0), logMax = log10(20000.0)
        for i in 0..<count {
            let t = Double(i) / Double(count - 1)
            freqs[i] = pow(10.0, logMin + t * (logMax - logMin))
        }
        var out = [Double](repeating: 0, count: count)
        txt.withCString { cstr in
            freqs.withUnsafeBufferPointer { fp in
                out.withUnsafeMutableBufferPointer { op in
                    klara_eq_eval_curve(cstr, 48000.0, fp.baseAddress, op.baseAddress, Int32(count))
                }
            }
        }
        curveDb = out
    }

    func toggleMicEngine() {
        if micRunning {
            micEngine.stop()
            micRunning = false
        } else {
            pushMicConfig()
            micEngine.sidetoneEnabled = sidetoneEnabled
            if micEngine.start() == nil {
                micRunning = true
            }
        }
    }

    func pushMicConfig() {
        let cfg = KlaraDspConfigC(
            aiDenoiseEnabled: aiDenoiseEnabled,
            aiEngine: Int32(aiEngine),
            aiDenoiseStrength: Float(aiStrength),
            vadGateThreshold: Float(keyGate),
            dereverbAmount: Float(dereverbAmount),
            inputGainDb: Float(inputGainDb),
            voiceFxEnabled: voiceFxEnabled,
            headsetMicMode: voiceFxEnabled && voicePresetIdx == 4,
            colorX: Float(colorX),
            colorY: Float(colorY),
            warmthAmount: Float(warmthAmount),
            deEsserAmount: Float(deEsserAmount),
            compAmount: Float(compAmount),
            funVoiceMode: Int32(funVoiceMode),
            funVoiceAmount: Float(funVoiceAmount),
            screamThreshDb: -16.0
        )
        micEngine.updateConfig(cfg)
        micEngine.sidetoneEnabled = sidetoneEnabled
        micEngine.auditionBypass = auditionBypass
    }

    // Bidirectional 2D Voice Studio linkage (identical math to Windows tray_app.cpp!)
    func applyCoupledVoiceRadar() {
        let k = max(0.0, min(1.0, masterPolish))
        warmthAmount  = max(0.0, min(1.0, (0.36 - 0.34 * colorX) * k))
        deEsserAmount = max(0.0, min(1.0, (0.46 + 0.30 * colorX) * k))
        compAmount    = max(0.0, min(1.0, (0.46 - 0.24 * colorY + 0.08 * abs(colorX)) * k))
        voiceFxEnabled = true
        pushMicConfig()
    }

    func syncVoicePadFromSliders(updateX: Bool, updateY: Bool) {
        masterPolish = max(0.0, min(1.0, (warmthAmount + deEsserAmount + compAmount) / 1.35))
        let kRef = max(0.35, masterPolish)
        if updateX {
            colorX = max(-1.0, min(1.0, ((deEsserAmount - warmthAmount) / kRef - 0.10) / 0.64))
        }
        if updateY {
            colorY = max(-1.0, min(1.0, (0.46 + 0.08 * abs(colorX) - (compAmount / kRef)) / 0.24))
        }
        voiceFxEnabled = true
        pushMicConfig()
    }

    func applyVoicePreset(_ idx: Int) {
        let presets: [(Double, Double, Double, Double, Double)] = [
            (0.00, -0.50, 0.00, 0.00, 0.00),
            (-0.35, -0.55, 0.45, 0.45, 0.55),
            (0.25,  0.42, 0.25, 0.40, 0.45),
            (0.35, -0.50, 0.15, 0.40, 0.45),
            (0.42, -0.75, 0.06, 0.50, 0.65)
        ]
        guard idx >= 0 && idx < presets.count else { return }
        voicePresetIdx = idx
        voiceFxEnabled = true
        (colorX, colorY, warmthAmount, deEsserAmount, compAmount) = presets[idx]
        masterPolish = max(0.0, min(1.0, (warmthAmount + deEsserAmount + compAmount) / 1.35))
        pushMicConfig()
    }

    func runOfflineWavTest() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.wav, .audio]
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        guard panel.runModal() == .OK, let inURL = panel.url else { return }
        let outURL = inURL.deletingPathExtension().appendingPathExtension("klara_clean.wav")
        pushMicConfig()
        if let err = micEngine.processWavFile(inputURL: inURL, outputURL: outURL) {
            wavTestNotice = err
        } else {
            wavTestNotice = outURL.lastPathComponent
        }
    }

    private func startTelemetryTimer() {
        telTimer = Timer.scheduledTimer(withTimeInterval: 0.05, repeats: true) { [weak self] _ in
            guard let self = self else { return }
            let tel = self.micEngine.getTelemetry()
            self.outputPeak = tel.outputPeak
            self.vadProb = tel.vadProb
            self.gateOpen = tel.gateOpen
            self.isRecordingAudition = self.micEngine.isRecordingAudition
            self.isPlayingAudition = self.micEngine.isPlayingAudition
            self.hasAuditionClip = self.micEngine.hasAuditionClip
            self.auditionDurationSec = self.micEngine.auditionDurationSec
            self.isSamplingNoise = self.micEngine.isSamplingNoise
            self.noiseSampleProgress = self.micEngine.noiseSampleProgress
            let nInfo = self.micEngine.getNoiseInfo()
            self.noiseProfileHas = nInfo.hasProfile
            self.noiseProfileActive = nInfo.active
            self.noiseFloorDb = nInfo.floorDb
            self.noiseDomHz = nInfo.dominantHz
        }
    }
}
