import SwiftUI

@main
struct KlaraApp: App {
    @State private var store = KlaraStore()

    var body: some Scene {
        Window("Klara", id: "main") {
            KlaraMainView(store: store)
        }
        .windowStyle(.titleBar)
        .defaultSize(width: 1180, height: 720)

        MenuBarExtra {
            KlaraMenuBarFlyout(store: store)
        } label: {
            Image(systemName: store.micMuted ? "waveform.slash" : "waveform")
        }
        .menuBarExtraStyle(.window)
    }
}
