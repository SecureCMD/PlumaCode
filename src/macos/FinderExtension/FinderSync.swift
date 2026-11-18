// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SecureCMD
//
// PlumaCode's Finder Sync extension (MAC-02, MAC-03): "Open in PlumaCode" on files and folders,
// "New File…" on the background of a folder, and a toolbar button with both. The extension
// runs in a sandbox and cannot create files itself: it only launches plumacode:// URLs, and
// the app (not sandboxed) checks them and does the work (see src/app/UrlRequest.h).

import Cocoa
import FinderSync

final class FinderSync: FIFinderSync {
    override init() {
        super.init()
        watchVolumes()
        let center = NSWorkspace.shared.notificationCenter
        center.addObserver(self, selector: #selector(volumesChanged(_:)),
                           name: NSWorkspace.didMountNotification, object: nil)
        center.addObserver(self, selector: #selector(volumesChanged(_:)),
                           name: NSWorkspace.didUnmountNotification, object: nil)
    }

    // Every folder: the startup disk (iCloud Drive and the Desktop are on it) and the
    // volumes that are mounted.
    private func watchVolumes() {
        var urls: Set<URL> = [URL(fileURLWithPath: "/")]
        let volumes = FileManager.default.mountedVolumeURLs(includingResourceValuesForKeys: nil,
                                                            options: [.skipHiddenVolumes]) ?? []
        urls.formUnion(volumes)
        FIFinderSyncController.default().directoryURLs = urls
    }

    @objc private func volumesChanged(_ notification: Notification) {
        watchVolumes()
    }

    // MARK: - Toolbar button

    override var toolbarItemName: String { "PlumaCode" }
    override var toolbarItemToolTip: String { text("New file, or open this folder in PlumaCode", "Nuevo archivo, o abrir esta carpeta en PlumaCode") }
    override var toolbarItemImage: NSImage {
        NSImage(systemSymbolName: "square.and.pencil", accessibilityDescription: "PlumaCode")
            ?? NSImage(named: NSImage.multipleDocumentsName)!
    }

    // NF-09: English or Spanish, as the system (the extension cannot read PlumaCode's settings).
    private func text(_ english: String, _ spanish: String) -> String {
        Locale.preferredLanguages.first?.hasPrefix("es") == true ? spanish : english
    }

    // MARK: - Menus

    override func menu(for kind: FIMenuKind) -> NSMenu? {
        let menu = NSMenu(title: "")
        switch kind {
        case .contextualMenuForItems:  // right click on files or folders
            menu.addItem(item(text("Open in PlumaCode", "Abrir en PlumaCode"), #selector(openSelected(_:))))
        case .contextualMenuForContainer:  // right click on the background of a folder
            menu.addItem(item(text("New File…", "Nuevo archivo…"), #selector(newFile(_:))))
        case .toolbarItemMenu:
            menu.addItem(item(text("New File…", "Nuevo archivo…"), #selector(newFile(_:))))
            menu.addItem(item(text("Open Folder in PlumaCode", "Abrir la carpeta en PlumaCode"), #selector(openFolder(_:))))
        default:
            return nil
        }
        return menu
    }

    private func item(_ title: String, _ action: Selector) -> NSMenuItem {
        let item = NSMenuItem(title: title, action: action, keyEquivalent: "")
        item.image = NSImage(systemSymbolName: "square.and.pencil", accessibilityDescription: nil)
        return item
    }

    @objc func newFile(_ sender: AnyObject?) {
        guard let dir = FIFinderSyncController.default().targetedURL() else { return }
        send("new-file", [("dir", dir.path)])
    }

    @objc func openSelected(_ sender: AnyObject?) {
        let urls = FIFinderSyncController.default().selectedItemURLs() ?? []
        // The app takes at most 100.
        send("open", urls.prefix(100).map { ("path", $0.path) })
    }

    @objc func openFolder(_ sender: AnyObject?) {
        guard let dir = FIFinderSyncController.default().targetedURL() else { return }
        send("open", [("path", dir.path)])
    }

    // plumacode://<action>?key=value&…, with everything but letters, digits and "-._~"
    // percent-encoded (paths may have "&", "=", "+" or "#").
    private func send(_ action: String, _ items: [(String, String)]) {
        guard !items.isEmpty else { return }
        let allowed = CharacterSet(charactersIn:
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~")
        let query = items.compactMap { key, value -> String? in
            guard let encoded = value.addingPercentEncoding(withAllowedCharacters: allowed) else { return nil }
            return "\(key)=\(encoded)"
        }.joined(separator: "&")
        if let url = URL(string: "plumacode://\(action)?\(query)") {
            NSWorkspace.shared.open(url)
        }
    }
}
