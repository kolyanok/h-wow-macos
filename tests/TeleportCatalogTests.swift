import Foundation

@main
struct TeleportCatalogTests {
    static func expect(_ value: Bool, _ message: String) {
        guard value else { fatalError("Catalog regression: " + message) }
    }
    static func expectFailure(_ message: String, _ action: () throws -> Void) {
        do { try action(); fatalError("Catalog regression: expected failure: " + message) }
        catch { expect(!error.localizedDescription.isEmpty, message + " should explain the error") }
    }
    static func point(_ id: String, x: Double = 10) -> TeleportLocation {
        TeleportLocation(id: id, name: "Своя точка 🧭", aliases: ["Home", "ДОМ"], category: "Свои точки",
                         mapID: 0, mapName: "Восточные королевства", x: x, y: -20, z: 30,
                         description: "Permanent user point", route: "Маршрут", sourceURL: "https://example.invalid/source",
                         clientFamilies: ["forever"], nameEn: "My point 🧭", categoryEn: "My places",
                         mapNameEn: "Eastern Kingdoms", descriptionEn: "User description", routeEn: "Route")
    }
    static func main() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent("hwow-catalog-" + UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let file = root.appendingPathComponent("settings/teleports.json")
        let builtin = point("preset")
        let store = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: file)
        expect(store.loadError == nil && store.locations == [builtin], "initial catalog remains bundled")
        expect(!FileManager.default.fileExists(atPath: file.path), "reading must not create a file")

        var custom = point(TeleportLocation.makeCustomID(), x: 15)
        custom.clientFamilies = ["forever", "midnight"]
        try store.upsert(custom)
        expect(store.isCustom(id: custom.id), "custom origin")
        let recreated = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: file)
        expect(recreated.loadError == nil && recreated.locations == [builtin, custom], "custom point persists across recreation")
        expect(recreated.locations.last?.sourceURL == custom.sourceURL, "optional metadata survives")
        expect(custom.supports(clientFamily: "forever") && custom.supports(clientFamily: "midnight"), "family scope persists")

        var edited = builtin
        edited.nameEn = "Edited preset"
        edited.x = 100
        try recreated.upsert(edited)
        let afterEdit = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: file)
        expect(afterEdit.locations == [edited, custom], "override replaces without duplicating ID")
        expect(!afterEdit.isCustom(id: builtin.id) && afterEdit.isModified(id: builtin.id), "preset origin retained")
        expect(afterEdit.locations[0].name == builtin.name && afterEdit.locations[0].routeEn == builtin.routeEn,
               "editing one language preserves the other language and route")
        try afterEdit.remove(id: builtin.id)
        let afterDelete = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: file)
        expect(afterDelete.locations == [custom], "preset tombstone survives recreation")
        var updatedBundle = builtin; updatedBundle.x = 222
        let afterUpdate = TeleportCatalogStore(bundledLocations: [updatedBundle], userFileURL: file)
        expect(afterUpdate.locations == [custom], "bundle update does not restore deleted preset")
        try afterUpdate.reset(id: builtin.id)
        expect(afterUpdate.locations == [updatedBundle, custom], "reset restores current bundled record")
        try afterUpdate.remove(id: custom.id)
        expect(TeleportCatalogStore(bundledLocations: [builtin], userFileURL: file).locations == [builtin],
               "custom deletion persists")

        let conflictFile = root.appendingPathComponent("conflict.json")
        let first = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: conflictFile)
        let stale = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: conflictFile)
        try first.upsert(custom)
        let bytesBeforeConflict = try Data(contentsOf: conflictFile)
        expectFailure("stale instance cannot discard another instance's changes") { try stale.upsert(point("second")) }
        expect(stale.locations == [builtin], "conflict keeps previous in-memory list")
        expect(try Data(contentsOf: conflictFile) == bytesBeforeConflict, "conflict preserves disk bytes")
        try stale.reload()
        try stale.upsert(point("second"))
        expect(stale.locations.count == 3, "reload merges before later edit")

        let corruptFile = root.appendingPathComponent("corrupt.json")
        let corrupt = Data("{this is not JSON".utf8)
        try corrupt.write(to: corruptFile)
        let damaged = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: corruptFile)
        expect(damaged.loadError != nil && damaged.locations == [builtin], "corrupt file reports error with bundled fallback")
        expectFailure("saving over corrupt data is blocked") { try damaged.upsert(custom) }
        expect(try Data(contentsOf: corruptFile) == corrupt, "corrupt bytes are never overwritten")
        try Data("{\"schemaVersion\":99,\"locations\":[]}".utf8).write(to: corruptFile)
        expectFailure("unknown schema is refused") { try damaged.reload() }
        try Data("{\"locations\":[]}".utf8).write(to: corruptFile)
        try damaged.reload()
        try damaged.upsert(custom)
        expect(damaged.loadError == nil && damaged.locations == [builtin, custom], "legacy document without version loads and can be saved")

        let duplicateFile = root.appendingPathComponent("duplicates.json")
        let duplicateJSON = try JSONEncoder().encode(TeleportCatalog(locations: [builtin, builtin]))
        try duplicateJSON.write(to: duplicateFile)
        expect(TeleportCatalogStore(bundledLocations: [builtin], userFileURL: duplicateFile).loadError != nil,
               "duplicate user IDs are refused instead of losing records")
        try Data("{}".utf8).write(to: duplicateFile)
        expect(TeleportCatalogStore(bundledLocations: [builtin], userFileURL: duplicateFile).loadError != nil,
               "empty unknown document is refused")

        let blockedParent = root.appendingPathComponent("not-a-directory")
        let marker = Data("leave this file alone".utf8)
        try marker.write(to: blockedParent)
        let blocked = TeleportCatalogStore(bundledLocations: [builtin], userFileURL: blockedParent.appendingPathComponent("teleports.json"))
        expectFailure("failed save is visible") { try blocked.upsert(custom) }
        expect(blocked.locations == [builtin] && !blocked.isModified(id: custom.id), "failed save is transactional")
        expect(try Data(contentsOf: blockedParent) == marker, "save failure preserves existing file")

        // Exercise the bounded Windows reader on every platform, including a
        // multibyte JSON file and both sides of the exact byte-size boundary.
        let boundedFile = root.appendingPathComponent("bounded.json")
        let smallBytes = try JSONEncoder().encode(TeleportCatalog(locations: [custom]))
        try smallBytes.write(to: boundedFile)
        expect(try TeleportCatalogStore.readBoundedFile(at: boundedFile) == smallBytes,
               "bounded reader preserves complete Unicode JSON bytes")
        let boundaryBytes = Data(repeating: 32, count: TeleportCatalogStore.maximumFileBytes)
        try boundaryBytes.write(to: boundedFile)
        expect(try TeleportCatalogStore.readBoundedFile(at: boundedFile) == boundaryBytes,
               "bounded reader accepts the exact size limit")
        var oversizedBytes = boundaryBytes; oversizedBytes.append(32)
        try oversizedBytes.write(to: boundedFile)
        expectFailure("bounded reader refuses oversized data") { _ = try TeleportCatalogStore.readBoundedFile(at: boundedFile) }
        expect(try Data(contentsOf: boundedFile) == oversizedBytes, "bounded reader never modifies an oversized file")

        for mutation: (inout TeleportLocation) -> Void in [
            { $0.x = .nan }, { $0.y = .infinity }, { $0.z = 17_000.01 },
            { $0.mapID = 100_001 }, { $0.name = " \n\t" }, { $0.category = "" }, { $0.mapName = "" }
        ] {
            var invalid = custom; mutation(&invalid)
            expect(!invalid.isValid, "invalid point is rejected")
            expectFailure("invalid user point cannot be persisted") { try damaged.upsert(invalid) }
        }
        var boundary = custom; boundary.x = 17_000; boundary.y = -17_000; boundary.mapID = 0
        expect(boundary.isValid, "coordinate boundary and map zero are valid")
        expect(custom.matches("дом") && custom.matches("my point") && custom.matches("🧭"), "native bilingual search and aliases")
        expect(!custom.matches("not a known place"), "native search rejects absent text")
        expect(catalogTrim("\u{00a0} \tСВОЯ ТОЧКА\n\u{3000}").lowercased() == "своя точка", "native Unicode trim")

        let catalogPath = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "resources/TeleportLocations.json"
        let catalog = TeleportCatalog.decode(try Data(contentsOf: URL(fileURLWithPath: catalogPath)))
        expect(catalog?.count == 99, "all 99 bundled records decode unchanged")
        print("Teleport catalog persistence tests passed: custom points, overrides, tombstones, legacy load, conflicts and transactional failures.")
    }
}
