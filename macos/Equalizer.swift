import SwiftUI

struct EqualizerPanel: View {
    @ObservedObject var studio: Studio
    @State private var selected: UUID?
    @State private var showQ = false
    @Environment(\.colorScheme) private var scheme
    private var c: Palette { Palette(scheme) }
    private var off: Bool { studio.mixer.mode == .off }
    private var eq: Equalizer { studio.mixer.current }
    private var peak: Double { off ? 0 : (studio.response.max() ?? 0) + eq.preamp }

    var body: some View {
        VStack(spacing: 8) {
            HStack {
                Text("EQ 调音台").font(.system(size: 14, weight: .bold))
                Spacer()
                Text(String(format: "峰值增益 %+.1f dB", peak)).font(.system(size: 11.5)).monospacedDigit()
                    .foregroundStyle(peak > 0.05 ? c.orange : c.green)
            }.frame(height: 30)
            HStack(spacing: 2) {
                ForEach(Mixer.Selection.allCases, id: \.self) { choice in
                    let active = studio.mixer.mode == choice
                    Button { studio.mixer.mode = choice } label: {
                        Text(choice.rawValue).foregroundStyle(active ? c.blue : c.muted)
                            .frame(maxWidth: .infinity).frame(height: 28)
                            .background(active ? (c.dark ? Color(red: 0.2, green: 0.26, blue: 0.34) : .white) : .clear,
                                        in: RoundedRectangle(cornerRadius: 8))
                            .shadow(color: .black.opacity(active ? 0.10 : 0), radius: 1, y: 1.5).contentShape(Rectangle())
                    }.buttonStyle(.plain)
                }
            }.padding(3).background(c.dark ? c.page : c.muted.opacity(0.13), in: RoundedRectangle(cornerRadius: 11))
            HStack(spacing: 6) {
                Text("输出:").foregroundStyle(c.muted)
                DeviceMenu(devices: studio.outputs, choice: $studio.speaker).disabled(studio.locked)
            }
            PresetBar(studio: studio, kind: .eq).disabled(off)
            GeometryReader { proxy in
                VStack(spacing: 8) {
                    ResponseGraph(curve: studio.response, bands: eq.bands, selected: $selected)
                        .frame(height: (proxy.size.height - 8) * 0.46).surface(c)
                    faders.surface(c)
                }
            }.disabled(off)
            HStack(spacing: 6) {
                Button("＋ 添加频段") {
                    let band = Band()
                    studio.mixer.current.bands.append(band)
                    selected = band.id
                }.disabled(eq.bands.count >= 32)
                Button("－ 删除选中") {
                    studio.mixer.current.bands.removeAll { $0.id == selected }
                    selected = nil
                }.disabled(selected == nil)
                Spacer()
                Button(showQ ? "隐藏 Q 值" : "显示 Q 值") { showQ.toggle() }
                Button("归零") { studio.mixer.current.flatten() }
            }.padding(.horizontal, 12).frame(height: 46).surface(c).disabled(off)
        }.padding(.horizontal, 14).padding(.vertical, 12).surface(c, card: true, radius: 15)
            .onChange(of: eq.bands.map(\.id)) { _, ids in
                if let selected, !ids.contains(selected) { self.selected = nil }
            }
    }

    private var faders: some View {
        GeometryReader { proxy in
            let width = (proxy.size.width - 16) / CGFloat(eq.bands.count + 1)
            ScrollViewReader { scroll in
                ScrollView(.horizontal, showsIndicators: width < 63) {
                    HStack(spacing: 0) {
                        Fader(value: $studio.mixer.current.preamp, label: "总增益", selected: false, master: true, showQ: showQ, select: { selected = nil })
                            .frame(width: max(63, width))
                        ForEach($studio.mixer.current.bands) { $band in
                            BandFader(band: $band, selected: $selected, showQ: showQ)
                                .frame(width: max(63, width)).id(band.id)
                        }
                    }.padding(.horizontal, 8).frame(height: proxy.size.height)
                }.onChange(of: selected) { _, id in if let id { scroll.scrollTo(id) } }
            }
        }
    }
}

private struct ResponseGraph: View {
    let curve: [Double]
    let bands: [Band]
    @Binding var selected: UUID?
    @Environment(\.colorScheme) private var scheme
    private var c: Palette { Palette(scheme) }
    private let labels = ["超低音", "低音", "中低频", "中频", "中高频", "高频"]

    var body: some View {
        GeometryReader { frame in
            Canvas { context, size in
                let rect = CGRect(x: 42, y: 28, width: max(1, size.width - 58), height: max(1, size.height - 52))
                func x(_ hz: Double) -> CGFloat { rect.minX + rect.width * max(0, min(1, log10(hz / 20) / 3)) }
                func y(_ db: Double) -> CGFloat { rect.midY - rect.height * max(-15, min(15, db)) / 30 }
                func line(_ start: CGPoint, _ end: CGPoint, _ color: Color) {
                    var path = Path()
                    path.move(to: start)
                    path.addLine(to: end)
                    context.stroke(path, with: .color(color), lineWidth: 0.7)
                }
                func label(_ text: String, _ x: CGFloat, _ y: CGFloat, _ color: Color) {
                    let title = Text(text).font(.system(size: 11)).foregroundStyle(color)
                    context.draw(title, at: CGPoint(x: x, y: y))
                }
                for (i, name) in labels.enumerated() {
                    let ratio = [0.075, 0.22, 0.37, 0.55, 0.735, 0.91][i]
                    label(name, rect.minX + ratio * rect.width, 14, c.muted)
                }
                for gain in stride(from: -12, through: 12, by: 6) {
                    let height = y(Double(gain))
                    line(CGPoint(x: rect.minX, y: height), CGPoint(x: rect.maxX, y: height), gain == 0 ? c.muted.opacity(0.32) : c.line)
                    label(gain > 0 ? "+\(gain)" : "\(gain)", 26, height, c.muted)
                }
                var last: CGFloat = -100
                let ticks = [20.0] + bands.map(\.frequency).sorted() + [20000.0]
                for hz in ticks {
                    let position = x(hz)
                    line(CGPoint(x: position, y: rect.minY), CGPoint(x: position, y: rect.maxY), c.line)
                    let tickX = hz == 20000 ? size.width - 19 : min(position, size.width - 56)
                    if tickX - last > 35 {
                        label(String(format: "%.0f", hz), tickX, size.height - 13, hz == 20 || hz == 20000 ? c.muted : c.ink)
                        last = tickX
                    }
                }
                var path = Path()
                for (i, db) in curve.enumerated() {
                    let pt = CGPoint(x: rect.minX + rect.width * CGFloat(i) / CGFloat(max(1, curve.count - 1)), y: y(db))
                    if i == 0 { path.move(to: pt) } else { path.addLine(to: pt) }
                }
                context.stroke(path, with: .color(c.blue), lineWidth: 1.25)
                path.addLine(to: CGPoint(x: rect.maxX, y: rect.midY))
                path.addLine(to: CGPoint(x: rect.minX, y: rect.midY))
                path.closeSubpath()
                context.fill(path, with: .linearGradient(Gradient(colors: [c.blue.opacity(0.28), c.blue.opacity(0.04), c.blue.opacity(0.28)]),
                                                         startPoint: CGPoint(x: 0, y: y(5)), endPoint: CGPoint(x: 0, y: y(-5))))
                if let band = bands.first(where: { $0.id == selected }) {
                    let px = x(band.frequency)
                    line(CGPoint(x: px, y: rect.minY), CGPoint(x: px, y: rect.maxY), c.orange)
                }
            }.contentShape(Rectangle()).onTapGesture(coordinateSpace: .local) { point in
                let position = (point.x - 42) / max(1, frame.size.width - 58) * 3
                selected = bands.min(by: { abs(log10($0.frequency / 20) - position) < abs(log10($1.frequency / 20) - position) })?.id
            }
        }
    }
}

private struct BandFader: View {
    @Binding var band: Band
    @Binding var selected: UUID?
    let showQ: Bool
    @State private var editing = false
    var body: some View {
        Fader(value: $band.gain, label: String(format: "%.0f", band.frequency), selected: selected == band.id,
              master: false, showQ: showQ, q: band.quality, select: { selected = band.id }, edit: { editing = true })
            .popover(isPresented: $editing) {
                Form {
                    Picker("类型", selection: $band.kind) {
                        ForEach(["PK", "LS", "HS", "LP", "HP", "NO", "BP", "AP"], id: \.self) { Text($0) }
                    }
                    field("频率 Hz", $band.frequency, 10...24000)
                    field("增益 dB", $band.gain, -30...30).disabled(!["PK", "LS", "HS"].contains(band.kind))
                    field("Q 值", $band.quality, 0.1...30)
                    Button("完成") { editing = false }.keyboardShortcut(.defaultAction)
                }.frame(width: 215).padding(16).buttonStyle(.automatic)
            }
    }
    private func field(_ label: String, _ value: Binding<Double>, _ range: ClosedRange<Double>) -> some View {
        TextField(label, value: Binding(get: { value.wrappedValue }, set: { newValue in
            guard newValue.isFinite else { return }
            value.wrappedValue = min(range.upperBound, max(range.lowerBound, newValue))
        }), format: .number.precision(.fractionLength(0...3)))
    }
}

private struct Fader: View {
    @Binding var value: Double
    let label: String
    let selected: Bool
    let master: Bool
    let showQ: Bool
    var q = 1.0
    let select: () -> Void
    var edit: (() -> Void)?
    @Environment(\.colorScheme) private var scheme
    private var c: Palette { Palette(scheme) }
    private var tint: Color { master ? c.blue : c.orange }
    var body: some View {
        VStack(spacing: 4) {
            Text(String(format: "%+.1f", value)).monospacedDigit()
            GeometryReader { proxy in
                let mid = proxy.size.height / 2
                let travel = max(1, mid - 8)
                let shift = travel * max(-1, min(1, -value / 15))
                ZStack {
                    Capsule().fill(c.line).frame(width: 4, height: travel * 2)
                    Capsule().fill(tint).frame(width: 4, height: abs(shift)).offset(y: shift / 2)
                    RoundedRectangle(cornerRadius: 4).fill(tint).frame(width: 20, height: 10)
                        .overlay(RoundedRectangle(cornerRadius: 4).stroke(.white.opacity(0.65), lineWidth: 0.8))
                        .shadow(color: .black.opacity(0.09), radius: 1, y: 1).offset(y: shift)
                }.frame(maxWidth: .infinity, maxHeight: .infinity).contentShape(Rectangle())
                    .gesture(DragGesture(minimumDistance: 0).onChanged { event in
                        select()
                        value = min(15, max(-15, ((mid - event.location.y) * 150 / travel).rounded() / 10))
                    })
            }
            if showQ { Text(master ? "dB" : String(format: "Q %.2f", q)).font(.system(size: 11)) }
            Button(label) { select(); edit?() }.buttonStyle(.plain).help(master ? "总增益" : "编辑频率、增益、Q 值和类型")
        }.padding(.top, 15).padding(.bottom, 12).foregroundStyle(selected ? c.blue : c.muted)
            .background(selected ? c.blue.opacity(0.06) : .clear, in: RoundedRectangle(cornerRadius: 9))
            .accessibilityElement(children: .contain).accessibilityLabel(label).accessibilityValue("\(value) dB")
            .accessibilityAdjustableAction { direction in value = max(-15, min(15, value + (direction == .increment ? 0.5 : -0.5))) }
    }
}
