import Foundation
import CoreAudio
import AudioToolbox
import AVFoundation

struct KlaraAudioDevice: Identifiable, Hashable {
    let id: AudioDeviceID
    let uid: String
    let name: String
    let isInput: Bool
    let isOutput: Bool
    let isVirtual: Bool
}

final class KlaraCoreAudioHelper {
    static func isVirtualDeviceName(_ name: String) -> Bool {
        let low = name.lowercased()
        return low.contains("blackhole") || low.contains("vb-cable") || low.contains("cable input")
            || low.contains("soundflower") || low.contains("loopback") || low.contains("virtual")
            || low.contains("klara tap")
    }

    static func listDevices() -> [KlaraAudioDevice] {
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioHardwarePropertyDevices,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        var size: UInt32 = 0
        guard AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size) == noErr,
              size > 0 else { return [] }

        let count = Int(size) / MemoryLayout<AudioDeviceID>.size
        var ids = [AudioDeviceID](repeating: 0, count: count)
        guard AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &ids) == noErr else {
            return []
        }

        var result: [KlaraAudioDevice] = []
        for devID in ids {
            let name = getStringProperty(devID, selector: kAudioObjectPropertyName) ?? "Audio Device"
            let uid  = getStringProperty(devID, selector: kAudioDevicePropertyDeviceUID) ?? "\(devID)"
            let inCh = channelCount(devID, scope: kAudioDevicePropertyScopeInput)
            let outCh = channelCount(devID, scope: kAudioDevicePropertyScopeOutput)
            if inCh == 0 && outCh == 0 { continue }
            if name.hasPrefix("Klara Tap Aggregate") { continue }
            result.append(KlaraAudioDevice(
                id: devID,
                uid: uid,
                name: name,
                isInput: inCh > 0,
                isOutput: outCh > 0,
                isVirtual: isVirtualDeviceName(name)
            ))
        }
        return result
    }

    static func defaultDeviceID(output: Bool) -> AudioDeviceID {
        var addr = AudioObjectPropertyAddress(
            mSelector: output ? kAudioHardwarePropertyDefaultOutputDevice : kAudioHardwarePropertyDefaultInputDevice,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        var devID: AudioDeviceID = 0
        var size = UInt32(MemoryLayout<AudioDeviceID>.size)
        AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &devID)
        return devID
    }

    static func setDefaultOutputDevice(_ devID: AudioDeviceID) {
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioHardwarePropertyDefaultOutputDevice,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        var id = devID
        AudioObjectSetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil,
                                   UInt32(MemoryLayout<AudioDeviceID>.size), &id)
    }

    static func getOutputVolume(_ devID: AudioDeviceID) -> Float {
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioHardwareServiceDeviceProperty_VirtualMainVolume,
            mScope: kAudioDevicePropertyScopeOutput,
            mElement: kAudioObjectPropertyElementMain
        )
        var vol: Float32 = 0.5
        var size = UInt32(MemoryLayout<Float32>.size)
        if AudioObjectHasProperty(devID, &addr),
           AudioObjectGetPropertyData(devID, &addr, 0, nil, &size, &vol) == noErr {
            return vol
        }
        return 0.5
    }

    static func setOutputVolume(_ devID: AudioDeviceID, volume: Float) {
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioHardwareServiceDeviceProperty_VirtualMainVolume,
            mScope: kAudioDevicePropertyScopeOutput,
            mElement: kAudioObjectPropertyElementMain
        )
        var vol = Float32(max(0.0, min(1.0, volume)))
        if AudioObjectHasProperty(devID, &addr) {
            AudioObjectSetPropertyData(devID, &addr, 0, nil, UInt32(MemoryLayout<Float32>.size), &vol)
        }
    }

    static func getMicMuted(_ devID: AudioDeviceID) -> Bool {
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioDevicePropertyMute,
            mScope: kAudioDevicePropertyScopeInput,
            mElement: kAudioObjectPropertyElementMain
        )
        var muted: UInt32 = 0
        var size = UInt32(MemoryLayout<UInt32>.size)
        if AudioObjectHasProperty(devID, &addr),
           AudioObjectGetPropertyData(devID, &addr, 0, nil, &size, &muted) == noErr {
            return muted != 0
        }
        return false
    }

    static func setMicMuted(_ devID: AudioDeviceID, muted: Bool) {
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioDevicePropertyMute,
            mScope: kAudioDevicePropertyScopeInput,
            mElement: kAudioObjectPropertyElementMain
        )
        var val: UInt32 = muted ? 1 : 0
        if AudioObjectHasProperty(devID, &addr) {
            AudioObjectSetPropertyData(devID, &addr, 0, nil, UInt32(MemoryLayout<UInt32>.size), &val)
        }
    }

    private static func getStringProperty(_ devID: AudioDeviceID, selector: AudioObjectPropertySelector) -> String? {
        var addr = AudioObjectPropertyAddress(
            mSelector: selector,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        var cfStr: Unmanaged<CFString>?
        var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
        guard AudioObjectGetPropertyData(devID, &addr, 0, nil, &size, &cfStr) == noErr,
              let unwrapped = cfStr?.takeRetainedValue() else { return nil }
        return unwrapped as String
    }

    private static func channelCount(_ devID: AudioDeviceID, scope: AudioObjectPropertyScope) -> Int {
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioDevicePropertyStreamConfiguration,
            mScope: scope,
            mElement: kAudioObjectPropertyElementMain
        )
        var size: UInt32 = 0
        guard AudioObjectGetPropertyDataSize(devID, &addr, 0, nil, &size) == noErr, size > 0 else { return 0 }
        let raw = UnsafeMutableRawPointer.allocate(byteCount: Int(size), alignment: MemoryLayout<AudioBufferList>.alignment)
        defer { raw.deallocate() }
        guard AudioObjectGetPropertyData(devID, &addr, 0, nil, &size, raw) == noErr else { return 0 }
        let abl = UnsafeMutableAudioBufferListPointer(raw.assumingMemoryBound(to: AudioBufferList.self))
        return abl.reduce(0) { $0 + Int($1.mNumberChannels) }
    }

    static func translateSelfPIDToProcessObject() -> AudioObjectID {
        var pid = getpid()
        var addr = AudioObjectPropertyAddress(
            mSelector: kAudioHardwarePropertyTranslatePIDToProcessObject,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        var procObj: AudioObjectID = kAudioObjectUnknown
        var size = UInt32(MemoryLayout<AudioObjectID>.size)
        AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr,
                                   UInt32(MemoryLayout<pid_t>.size), &pid, &size, &procObj)
        return procObj
    }
}

// MARK: - macOS 14.2+ Core Audio Process Tap System EQ Engine
final class KlaraSystemEqEngine {
    private var eqHandle: OpaquePointer?
    private var tapID: AudioObjectID = kAudioObjectUnknown
    private var aggDeviceID: AudioObjectID = kAudioObjectUnknown
    private var ioProcID: AudioDeviceIOProcID?
    private(set) var isRunning: Bool = false
    private var scratchIn = [Float](repeating: 0, count: 8192)
    private var scratchOut = [Float](repeating: 0, count: 8192)

    init() {
        eqHandle = klara_eq_create()
        klara_eq_configure(eqHandle, 48000.0, 2)
    }

    deinit {
        stop()
        if let h = eqHandle { klara_eq_destroy(h) }
    }

    func applyEqText(_ text: String) {
        guard let h = eqHandle else { return }
        text.withCString { cstr in
            _ = klara_eq_load_text(h, cstr)
        }
    }

    func start(outputDeviceUID: String) -> String? {
        stop()
        guard #available(macOS 14.2, *) else {
            return "Requires macOS 14.2+"
        }

        let selfObj = KlaraCoreAudioHelper.translateSelfPIDToProcessObject()
        let exclude = (selfObj != kAudioObjectUnknown) ? [selfObj] : []
        let tapDesc = CATapDescription(stereoGlobalTapButExcludeProcesses: exclude)
        tapDesc.name = "Klara System EQ Tap"
        tapDesc.isPrivate = true
        tapDesc.muteBehavior = .mutedWhenTapped

        var newTapID: AudioObjectID = kAudioObjectUnknown
        let tapStatus = AudioHardwareCreateProcessTap(tapDesc, &newTapID)
        guard tapStatus == noErr else {
            return "Process Tap permission required (OSStatus \(tapStatus))"
        }
        tapID = newTapID

        let tapUID = tapDesc.uuid.uuidString
        let aggDesc: [String: Any] = [
            kAudioAggregateDeviceNameKey: "Klara Tap Aggregate",
            kAudioAggregateDeviceUIDKey: "com.klara.audio.tap.\(UUID().uuidString)",
            kAudioAggregateDeviceMainSubDeviceKey: outputDeviceUID,
            kAudioAggregateDeviceIsPrivateKey: true,
            kAudioAggregateDeviceIsStackedKey: false,
            kAudioAggregateDeviceTapAutoStartKey: true,
            kAudioAggregateDeviceSubDeviceListKey: [
                [kAudioSubDeviceUIDKey: outputDeviceUID]
            ],
            kAudioAggregateDeviceTapListKey: [
                [
                    kAudioSubTapDriftCompensationKey: true,
                    kAudioSubTapUIDKey: tapUID
                ]
            ]
        ]

        var newAggID: AudioObjectID = kAudioObjectUnknown
        let aggStatus = AudioHardwareCreateAggregateDevice(aggDesc as CFDictionary, &newAggID)
        guard aggStatus == noErr else {
            AudioHardwareDestroyProcessTap(newTapID)
            tapID = kAudioObjectUnknown
            return "Failed to create aggregate device (OSStatus \(aggStatus))"
        }
        aggDeviceID = newAggID

        // Query actual sample rate of aggregate device
        var srAddr = AudioObjectPropertyAddress(
            mSelector: kAudioDevicePropertyNominalSampleRate,
            mScope: kAudioObjectPropertyScopeGlobal,
            mElement: kAudioObjectPropertyElementMain
        )
        var sr: Float64 = 48000.0
        var srSize = UInt32(MemoryLayout<Float64>.size)
        AudioObjectGetPropertyData(aggDeviceID, &srAddr, 0, nil, &srSize, &sr)
        klara_eq_configure(eqHandle, sr > 8000 ? sr : 48000.0, 2)

        let eqPtr = eqHandle
        var procID: AudioDeviceIOProcID?
        let procStatus = AudioDeviceCreateIOProcIDWithBlock(&procID, aggDeviceID, nil) { [weak self] _, inInputData, _, outOutputData, _ in
            guard let self = self, let eqPtr = eqPtr else { return }
            let inList = UnsafeMutableAudioBufferListPointer(UnsafeMutablePointer(mutating: inInputData))
            let outList = UnsafeMutableAudioBufferListPointer(outOutputData)
            guard !inList.isEmpty, !outList.isEmpty else { return }

            let inBuf = inList[0]
            let outBuf = outList[0]
            guard let inData = inBuf.mData?.assumingMemoryBound(to: Float.self),
                  let outData = outBuf.mData?.assumingMemoryBound(to: Float.self) else { return }

            let inCh = max(1, Int(inBuf.mNumberChannels))
            let outCh = max(1, Int(outBuf.mNumberChannels))
            let frames = Int(inBuf.mDataByteSize) / (MemoryLayout<Float>.size * inCh)
            guard frames > 0, frames * 2 <= self.scratchIn.count else { return }

            if inCh == 2 && outCh == 2 {
                klara_eq_process(eqPtr, inData, outData, UInt32(frames))
            } else {
                for f in 0..<frames {
                    self.scratchIn[f * 2] = inData[f * inCh]
                    self.scratchIn[f * 2 + 1] = inData[f * inCh + min(1, inCh - 1)]
                }
                self.scratchIn.withUnsafeBufferPointer { ip in
                    self.scratchOut.withUnsafeMutableBufferPointer { op in
                        klara_eq_process(eqPtr, ip.baseAddress, op.baseAddress, UInt32(frames))
                    }
                }
                for f in 0..<frames {
                    outData[f * outCh] = self.scratchOut[f * 2]
                    if outCh > 1 { outData[f * outCh + 1] = self.scratchOut[f * 2 + 1] }
                }
            }
        }
        guard procStatus == noErr, let validProcID = procID else {
            stop()
            return "Failed to register Core Audio IOProc (OSStatus \(procStatus))"
        }
        ioProcID = validProcID

        let startStatus = AudioDeviceStart(aggDeviceID, validProcID)
        guard startStatus == noErr else {
            stop()
            return "Failed to start System EQ stream (OSStatus \(startStatus))"
        }

        isRunning = true
        return nil
    }

    func stop() {
        if aggDeviceID != kAudioObjectUnknown, let proc = ioProcID {
            AudioDeviceStop(aggDeviceID, proc)
            AudioDeviceDestroyIOProcID(aggDeviceID, proc)
            ioProcID = nil
        }
        if aggDeviceID != kAudioObjectUnknown {
            AudioHardwareDestroyAggregateDevice(aggDeviceID)
            aggDeviceID = kAudioObjectUnknown
        }
        if tapID != kAudioObjectUnknown {
            if #available(macOS 14.2, *) {
                AudioHardwareDestroyProcessTap(tapID)
            }
            tapID = kAudioObjectUnknown
        }
        isRunning = false
    }
}

// MARK: - Mic Studio + 10s RAM A/B Audition + 4s Noise Learner + Wooden Droplet Cues
final class KlaraMicEngine {
    private let dspHandle: OpaquePointer?
    private let engine = AVAudioEngine()
    private let playerNode = AVAudioPlayerNode()
    private let cueNode = AVAudioPlayerNode()
    private let format48kStereo = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 2)!
    private let format48kMono = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 1)!

    private var converter: AVAudioConverter?
    private(set) var isRunning = false
    private(set) var isRecordingAudition = false
    private(set) var isPlayingAudition = false
    private(set) var isSamplingNoise = false
    var auditionBypass = false
    var sidetoneEnabled = false

    private let lock = NSLock()
    private var auditionClip: [Float] = []
    private var auditionCursor: Int = 0
    private var dryDelayBuf = [Float](repeating: 0, count: 4096)
    private var dryDelayPos: Int = 0
    private var bypassMix: Float = 0.0
    private var noiseSampleBuf: [Float] = []
    private var auditionTimer: DispatchSourceTimer?

    private var volPopBuf: AVAudioPCMBuffer?
    private var cueHighBuf: AVAudioPCMBuffer?
    private var cueLowBuf: AVAudioPCMBuffer?

    init() {
        dspHandle = klara_dsp_create()
        engine.attach(playerNode)
        engine.attach(cueNode)
        engine.connect(playerNode, to: engine.mainMixerNode, format: format48kStereo)
        engine.connect(cueNode, to: engine.mainMixerNode, format: format48kMono)
        buildWoodenDropletCues()
    }

    deinit {
        stop()
        if let h = dspHandle { klara_dsp_destroy(h) }
    }

    var isDeepFilterAvailable: Bool { klara_dsp_df_available() }

    var hasAuditionClip: Bool {
        lock.lock(); defer { lock.unlock() }
        return auditionClip.count >= 4800
    }

    var auditionDurationSec: Double {
        lock.lock(); defer { lock.unlock() }
        return Double(auditionClip.count) / 48000.0
    }

    var noiseSampleProgress: Double {
        lock.lock(); defer { lock.unlock() }
        return min(1.0, Double(noiseSampleBuf.count) / (48000.0 * 4.0))
    }

    func updateConfig(_ cfg: KlaraDspConfigC) {
        guard let h = dspHandle else { return }
        var copy = cfg
        klara_dsp_set_config(h, &copy)
    }

    func getTelemetry() -> KlaraDspTelemetryC {
        var tel = KlaraDspTelemetryC(inputPeak: 0, outputPeak: 0, vadProb: 0, gateOpen: false, deepFilterActive: false, silenceSleeping: false)
        if let h = dspHandle { klara_dsp_get_telemetry(h, &tel) }
        return tel
    }

    func getNoiseInfo() -> KlaraNoiseProfileC {
        var info = KlaraNoiseProfileC(active: false, hasProfile: false, floorDb: -72, dominantHz: 0, recommendedAi: 0.6)
        if let h = dspHandle { klara_dsp_get_noise_info(h, &info) }
        return info
    }

    func toggleNoiseProfile() {
        let info = getNoiseInfo()
        if let h = dspHandle { klara_dsp_set_noise_enabled(h, !info.active) }
    }

    func clearNoiseProfile() {
        if let h = dspHandle { klara_dsp_clear_noise(h) }
    }

    func start() -> String? {
        if isRunning { return nil }
        klara_dsp_reset(dspHandle)
        klara_dsp_warmup(dspHandle)

        let inputNode = engine.inputNode
        let hwFmt = inputNode.outputFormat(forBus: 0)
        guard hwFmt.sampleRate > 0 else { return "No active microphone input format" }
        converter = AVAudioConverter(from: hwFmt, to: format48kMono)

        inputNode.removeTap(onBus: 0)
        inputNode.installTap(onBus: 0, bufferSize: 960, format: hwFmt) { [weak self] buf, _ in
            self?.handleMicBuffer(buf)
        }

        do {
            try engine.start()
            if !playerNode.isPlaying { playerNode.play() }
            if !cueNode.isPlaying { cueNode.play() }
            isRunning = true
            return nil
        } catch {
            return error.localizedDescription
        }
    }

    func stop() {
        stopAuditionPlayback()
        isRecordingAudition = false
        isSamplingNoise = false
        engine.inputNode.removeTap(onBus: 0)
        if engine.isRunning { engine.stop() }
        isRunning = false
    }

    func startAuditionRecord() {
        stopAuditionPlayback()
        if !isRunning { _ = start() }
        lock.lock()
        auditionClip.removeAll(keepingCapacity: true)
        auditionClip.reserveCapacity(48000 * 10)
        lock.unlock()
        isRecordingAudition = true
    }

    func stopAuditionRecord() {
        isRecordingAudition = false
    }

    func clearAuditionClip() {
        stopAuditionPlayback()
        lock.lock()
        auditionClip.removeAll()
        auditionCursor = 0
        lock.unlock()
    }

    func startNoiseSample() {
        stopAuditionPlayback()
        isRecordingAudition = false
        if !isRunning { _ = start() }
        lock.lock()
        noiseSampleBuf.removeAll(keepingCapacity: true)
        noiseSampleBuf.reserveCapacity(48000 * 4)
        lock.unlock()
        isSamplingNoise = true
    }

    func cancelNoiseSample() {
        isSamplingNoise = false
    }

    func startAuditionPlayback() {
        guard hasAuditionClip else { return }
        if !engine.isRunning {
            do { try engine.start() } catch { return }
        }
        if !playerNode.isPlaying { playerNode.play() }
        lock.lock()
        auditionCursor = 0
        dryDelayBuf = [Float](repeating: 0, count: 4096)
        dryDelayPos = 0
        bypassMix = auditionBypass ? 1.0 : 0.0
        lock.unlock()
        isPlayingAudition = true

        let timer = DispatchSource.makeTimerSource(queue: DispatchQueue.global(qos: .userInteractive))
        timer.schedule(deadline: .now(), repeating: .milliseconds(10))
        timer.setEventHandler { [weak self] in
            self?.pumpAuditionBlock()
        }
        auditionTimer = timer
        timer.resume()
    }

    func stopAuditionPlayback() {
        auditionTimer?.cancel()
        auditionTimer = nil
        isPlayingAudition = false
        playerNode.stop()
        if engine.isRunning { playerNode.play() }
    }

    func processWavFile(inputURL: URL, outputURL: URL) -> String? {
        do {
            let inFile = try AVAudioFile(forReading: inputURL)
            let srcFmt = inFile.processingFormat
            guard let conv = AVAudioConverter(from: srcFmt, to: format48kMono) else {
                return "Unsupported WAV format"
            }
            let frameCount = AVAudioFrameCount(inFile.length)
            guard let srcBuf = AVAudioPCMBuffer(pcmFormat: srcFmt, frameCapacity: frameCount) else {
                return "Allocation failed"
            }
            try inFile.read(into: srcBuf)
            let outCap = AVAudioFrameCount(Double(frameCount) * 48000.0 / srcFmt.sampleRate) + 1024
            guard let monoBuf = AVAudioPCMBuffer(pcmFormat: format48kMono, frameCapacity: outCap) else {
                return "Allocation failed"
            }
            var provided = false
            var convErr: NSError?
            conv.convert(to: monoBuf, error: &convErr) { _, outStatus in
                if provided { outStatus.pointee = .endOfStream; return nil }
                provided = true; outStatus.pointee = .haveData; return srcBuf
            }
            let n = Int(monoBuf.frameLength)
            guard n > 0, let monoPtr = monoBuf.floatChannelData?[0] else { return "Empty WAV" }

            guard let outBuf = AVAudioPCMBuffer(pcmFormat: format48kStereo, frameCapacity: AVAudioFrameCount(n)),
                  let outL = outBuf.floatChannelData?[0], let outR = outBuf.floatChannelData?[1] else {
                return "Output buffer error"
            }
            outBuf.frameLength = AVAudioFrameCount(n)
            var inter = [Float](repeating: 0, count: 480 * 2)
            klara_dsp_reset(dspHandle)
            klara_dsp_warmup(dspHandle)
            var off = 0
            while off < n {
                let chunk = min(480, n - off)
                inter.withUnsafeMutableBufferPointer { op in
                    klara_dsp_process(dspHandle, monoPtr.advanced(by: off), op.baseAddress, Int32(chunk))
                }
                for i in 0..<chunk {
                    outL[off + i] = inter[i * 2]
                    outR[off + i] = inter[i * 2 + 1]
                }
                off += chunk
            }
            let outFile = try AVAudioFile(forWriting: outputURL, settings: format48kStereo.settings)
            try outFile.write(from: outBuf)
            return nil
        } catch {
            return error.localizedDescription
        }
    }

    func playCue(_ kind: Int) {
        if !engine.isRunning {
            do { try engine.start() } catch { return }
        }
        if !cueNode.isPlaying { cueNode.play() }
        let buf = (kind == 1) ? cueHighBuf : ((kind == 2) ? cueLowBuf : volPopBuf)
        if let b = buf {
            cueNode.scheduleBuffer(b, at: nil, options: .interrupts, completionHandler: nil)
        }
    }

    private func handleMicBuffer(_ buf: AVAudioPCMBuffer) {
        guard let conv = converter else { return }
        let ratio = 48000.0 / max(8000.0, buf.format.sampleRate)
        let cap = AVAudioFrameCount(Double(buf.frameLength) * ratio) + 64
        guard let mono = AVAudioPCMBuffer(pcmFormat: format48kMono, frameCapacity: cap) else { return }
        var fed = false
        var err: NSError?
        conv.convert(to: mono, error: &err) { _, status in
            if fed { status.pointee = .noDataNow; return nil }
            fed = true; status.pointee = .haveData; return buf
        }
        let n = Int(mono.frameLength)
        guard n > 0, let ptr = mono.floatChannelData?[0] else { return }

        if isRecordingAudition {
            lock.lock()
            let remain = max(0, 48000 * 10 - auditionClip.count)
            let take = min(n, remain)
            for i in 0..<take { auditionClip.append(ptr[i]) }
            if auditionClip.count >= 48000 * 10 { isRecordingAudition = false }
            lock.unlock()
        } else if isSamplingNoise {
            var completed: [Float]? = nil
            lock.lock()
            let remain = max(0, 48000 * 4 - noiseSampleBuf.count)
            let take = min(n, remain)
            for i in 0..<take { noiseSampleBuf.append(ptr[i]) }
            if noiseSampleBuf.count >= 48000 * 4 {
                completed = noiseSampleBuf
                isSamplingNoise = false
            }
            lock.unlock()
            if let pcm = completed, let h = dspHandle {
                pcm.withUnsafeBufferPointer { bp in
                    var info = KlaraNoiseProfileC(active: false, hasProfile: false, floorDb: -72, dominantHz: 0, recommendedAi: 0.6)
                    klara_dsp_learn_noise(h, bp.baseAddress, Int32(pcm.count), &info)
                }
            }
        }

        if isPlayingAudition { return }

        var stereo = [Float](repeating: 0, count: n * 2)
        stereo.withUnsafeMutableBufferPointer { op in
            klara_dsp_process(dspHandle, ptr, op.baseAddress, Int32(n))
        }
        if sidetoneEnabled, let pb = AVAudioPCMBuffer(pcmFormat: format48kStereo, frameCapacity: AVAudioFrameCount(n)),
           let l = pb.floatChannelData?[0], let r = pb.floatChannelData?[1] {
            pb.frameLength = AVAudioFrameCount(n)
            for i in 0..<n { l[i] = stereo[i * 2]; r[i] = stereo[i * 2 + 1] }
            playerNode.scheduleBuffer(pb, completionHandler: nil)
        }
    }

    private func pumpAuditionBlock() {
        let frames = 480
        var monoIn = [Float](repeating: 0, count: frames)
        lock.lock()
        let count = auditionClip.count
        guard count >= 4800 else { lock.unlock(); return }
        for i in 0..<frames {
            monoIn[i] = auditionClip[auditionCursor % count]
            auditionCursor = (auditionCursor + 1) % count
        }
        lock.unlock()

        var stereo = [Float](repeating: 0, count: frames * 2)
        monoIn.withUnsafeBufferPointer { ip in
            stereo.withUnsafeMutableBufferPointer { op in
                klara_dsp_process(dspHandle, ip.baseAddress, op.baseAddress, Int32(frames))
            }
        }

        // Exact delay-aligned dry tap + 6ms click-free crossfade (matching Windows WasapiRouter!)
        let delayTap = max(0, min(4095, Int(klara_dsp_latency_samples(dspHandle))))
        let target: Float = auditionBypass ? 1.0 : 0.0
        let step: Float = 1.0 / 288.0
        guard let pb = AVAudioPCMBuffer(pcmFormat: format48kStereo, frameCapacity: AVAudioFrameCount(frames)),
              let l = pb.floatChannelData?[0], let r = pb.floatChannelData?[1] else { return }
        pb.frameLength = AVAudioFrameCount(frames)

        for i in 0..<frames {
            dryDelayBuf[dryDelayPos] = monoIn[i]
            let dry = dryDelayBuf[(dryDelayPos - delayTap) & 4095]
            dryDelayPos = (dryDelayPos + 1) & 4095
            if bypassMix < target { bypassMix = min(target, bypassMix + step) }
            else if bypassMix > target { bypassMix = max(target, bypassMix - step) }
            let m = bypassMix
            l[i] = stereo[i * 2] * (1.0 - m) + dry * m
            r[i] = stereo[i * 2 + 1] * (1.0 - m) + dry * m
        }
        playerNode.scheduleBuffer(pb, completionHandler: nil)
    }

    private func buildWoodenDropletCues() {
        let sr = 48000.0
        let twoPi = Double.pi * 2.0
        func makeBuf(_ samples: [Float]) -> AVAudioPCMBuffer? {
            guard let b = AVAudioPCMBuffer(pcmFormat: format48kMono, frameCapacity: AVAudioFrameCount(samples.count)),
                  let ptr = b.floatChannelData?[0] else { return nil }
            b.frameLength = AVAudioFrameCount(samples.count)
            for i in 0..<samples.count { ptr[i] = samples[i] }
            return b
        }
        var pop = [Float](repeating: 0, count: 1344)
        var ph = 0.0
        for i in 0..<1344 {
            let t = Double(i) / sr
            let u = Double(i) / 1344.0
            ph += twoPi * (470.0 + 240.0 * u) / sr
            let atk = min(1.0, t / 0.0016)
            let dec = exp(-t / 0.0068)
            let tail = (i > 1224) ? Double(1344 - i) / 120.0 : 1.0
            pop[i] = Float((sin(ph) + 0.18 * sin(ph * 2.0)) * atk * dec * tail * 0.42)
        }
        volPopBuf = makeBuf(pop)

        func pair(_ f1s: Double, _ f1e: Double, _ ms1: Int, _ d1: Double, _ a1: Double,
                  _ gap: Int, _ f2s: Double, _ f2e: Double, _ ms2: Int, _ d2: Double, _ a2: Double, _ h2: Double) -> AVAudioPCMBuffer? {
            let n1 = 48 * ms1, ng = 48 * gap, n2 = 48 * ms2
            var out = [Float](repeating: 0, count: n1 + ng + n2)
            var p1 = 0.0, p2 = 0.0
            for i in 0..<out.count {
                if i < n1 {
                    let t = Double(i) / sr, u = Double(i) / Double(n1)
                    p1 += twoPi * (f1s + (f1e - f1s) * u) / sr
                    let tail = (i > n1 - 180) ? Double(n1 - i) / 180.0 : 1.0
                    out[i] = Float((sin(p1) + h2 * sin(p1 * 2.0)) * min(1.0, t / 0.0028) * exp(-t / d1) * tail * a1)
                } else if i >= n1 + ng {
                    let loc = i - (n1 + ng), t = Double(loc) / sr, u = Double(loc) / Double(n2)
                    p2 += twoPi * (f2s + (f2e - f2s) * u) / sr
                    let tail = (loc > n2 - 240) ? Double(n2 - loc) / 240.0 : 1.0
                    out[i] = Float((sin(p2) + h2 * sin(p2 * 2.0)) * min(1.0, t / 0.0028) * exp(-t / d2) * tail * a2)
                }
            }
            return makeBuf(out)
        }
        cueHighBuf = pair(470, 550, 42, 0.014, 0.22, 18, 620, 740, 72, 0.022, 0.25, 0.14)
        cueLowBuf  = pair(490, 445, 46, 0.016, 0.24, 20, 365, 320, 82, 0.026, 0.27, 0.10)
    }
}
