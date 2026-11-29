import Foundation

/// Shared data and user edits. The bundled catalog remains read-only; the
/// per-user overlay contains custom points, overrides and deleted preset IDs.
struct TeleportLocation: Codable, Equatable {
    static let coordinateLimit = 17_000.0
    var id: String
    var name: String
    var aliases: [String] = []
    var category: String
    var mapID: UInt32
    var mapName: String
    var x: Double
    var y: Double
    var z: Double
    var description: String
    var route: String? = nil
    var sourceURL: String? = nil
    var clientFamilies: [String]? = nil
    var unavailableReason: String? = nil
    var nameEn: String? = nil
    var categoryEn: String? = nil
    var mapNameEn: String? = nil
    var descriptionEn: String? = nil
    var routeEn: String? = nil
    var unavailableReasonEn: String? = nil

    enum CodingKeys: String, CodingKey {
        case id, name, aliases, category, mapID, mapName, x, y, z, description
        case route, sourceURL, clientFamilies, unavailableReason, nameEn, categoryEn
        case mapNameEn, descriptionEn, routeEn, unavailableReasonEn
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        id = try c.decode(String.self, forKey: .id)
        name = try c.decode(String.self, forKey: .name)
        aliases = try c.decodeIfPresent([String].self, forKey: .aliases) ?? []
        category = try c.decode(String.self, forKey: .category)
        mapID = try c.decode(UInt32.self, forKey: .mapID)
        mapName = try c.decode(String.self, forKey: .mapName)
        x = try c.decode(Double.self, forKey: .x)
        y = try c.decode(Double.self, forKey: .y)
        z = try c.decode(Double.self, forKey: .z)
        description = try c.decodeIfPresent(String.self, forKey: .description) ?? ""
        route = try c.decodeIfPresent(String.self, forKey: .route)
        sourceURL = try c.decodeIfPresent(String.self, forKey: .sourceURL)
        clientFamilies = try c.decodeIfPresent([String].self, forKey: .clientFamilies)
        unavailableReason = try c.decodeIfPresent(String.self, forKey: .unavailableReason)
        nameEn = try c.decodeIfPresent(String.self, forKey: .nameEn)
        categoryEn = try c.decodeIfPresent(String.self, forKey: .categoryEn)
        mapNameEn = try c.decodeIfPresent(String.self, forKey: .mapNameEn)
        descriptionEn = try c.decodeIfPresent(String.self, forKey: .descriptionEn)
        routeEn = try c.decodeIfPresent(String.self, forKey: .routeEn)
        unavailableReasonEn = try c.decodeIfPresent(String.self, forKey: .unavailableReasonEn)
    }

    init(id: String, name: String, aliases: [String] = [], category: String,
         mapID: UInt32, mapName: String, x: Double, y: Double, z: Double,
         description: String = "", route: String? = nil, sourceURL: String? = nil,
         clientFamilies: [String]? = nil, unavailableReason: String? = nil,
         nameEn: String? = nil, categoryEn: String? = nil, mapNameEn: String? = nil,
         descriptionEn: String? = nil, routeEn: String? = nil,
         unavailableReasonEn: String? = nil) {
        self.id = id; self.name = name; self.aliases = aliases; self.category = category
        self.mapID = mapID; self.mapName = mapName; self.x = x; self.y = y; self.z = z
        self.description = description; self.route = route; self.sourceURL = sourceURL
        self.clientFamilies = clientFamilies; self.unavailableReason = unavailableReason
        self.nameEn = nameEn; self.categoryEn = categoryEn; self.mapNameEn = mapNameEn
        self.descriptionEn = descriptionEn; self.routeEn = routeEn
        self.unavailableReasonEn = unavailableReasonEn
    }

    static func makeCustomID() -> String { "custom-" + UUID().uuidString.lowercased() }

    private func display(_ russian: String, _ english: String?) -> String {
        AppLanguage.current.usesEnglish ? (english ?? L(russian)) : russian
    }
    var displayName: String { display(name, nameEn) }
    var displayCategory: String { display(category, categoryEn) }
    var displayMapName: String { display(mapName, mapNameEn) }
    var displayMap: String { displayMapName }
    var displayDescription: String { display(description, descriptionEn) }
    var displayRoute: String? { route.map { display($0, routeEn) } }
    var unavailableNote: String? {
        let value = AppLanguage.current.usesEnglish ? unavailableReasonEn ?? unavailableReason : unavailableReason ?? unavailableReasonEn
        guard let value, !catalogTrim(value).isEmpty else { return nil }
        return value
    }
    var disabledReason: String? { unavailableNote }
    var isAvailable: Bool {
        [unavailableReason, unavailableReasonEn].compactMap { $0 }.allSatisfy { catalogTrim($0).isEmpty }
    }
    var isValid: Bool {
        !catalogTrim(id).isEmpty && id.utf8.count <= 256
            && !catalogTrim(name).isEmpty && name.utf8.count <= 1024
            && !catalogTrim(category).isEmpty && category.utf8.count <= 512
            && !catalogTrim(mapName).isEmpty && mapName.utf8.count <= 1024
            && mapID <= 100_000
            && [x, y, z].allSatisfy { $0.isFinite && abs($0) <= Self.coordinateLimit }
            && aliases.count <= 128 && aliases.allSatisfy { $0.utf8.count <= 1024 }
            && description.utf8.count <= 65_536
            && [nameEn, categoryEn, mapNameEn].allSatisfy { $0.map { !catalogTrim($0).isEmpty && $0.utf8.count <= 1024 } ?? true }
            && [id, name, category, mapName, description].allSatisfy { !$0.utf8.contains(0) }
            && (clientFamilies?.allSatisfy { !catalogTrim($0).isEmpty && $0.utf8.count <= 128 } ?? true)
    }
    var searchableText: String {
        ([id, name, category, mapName, description, route ?? "", nameEn ?? "", categoryEn ?? "",
          mapNameEn ?? "", descriptionEn ?? "", routeEn ?? ""] + aliases).joined(separator: " ")
    }
    func supports(clientFamily: String) -> Bool {
        (clientFamilies ?? ["forever"]).contains(clientFamily)
    }
    func matches(_ normalizedQuery: String) -> Bool {
        let values = [id, name, nameEn ?? "", mapName, mapNameEn ?? "", category,
                      categoryEn ?? "", description, descriptionEn ?? "", route ?? "", routeEn ?? ""] + aliases
        return values.contains { catalogContains($0, normalizedQuery) }
    }
}

/// Foundation NSString folding/contains can trap in CrossOver; keep catalog
/// normalization and substring matching entirely in Swift's native views.
func catalogTrim(_ value: String) -> String {
    let scalars = value.unicodeScalars
    var first = scalars.startIndex, last = scalars.endIndex
    while first != last, scalars[first].properties.isWhitespace { first = scalars.index(after: first) }
    while first != last {
        let previous = scalars.index(before: last)
        guard scalars[previous].properties.isWhitespace else { break }
        last = previous
    }
    return String(scalars[first..<last])
}

private func catalogContains(_ value: String, _ normalizedQuery: String) -> Bool {
    let needle = Array(normalizedQuery.utf8)
    if needle.isEmpty { return true }
    let bytes = Array(value.lowercased().utf8)
    guard bytes.count >= needle.count else { return false }
    for start in 0...(bytes.count - needle.count) {
        var offset = 0
        while offset < needle.count, bytes[start + offset] == needle[offset] { offset += 1 }
        if offset == needle.count { return true }
    }
    return false
}

struct TeleportCatalog: Codable {
    var schemaVersion = 1
    var locations: [TeleportLocation]
    static let fallback = TeleportLocation(id: "gm-island", name: "Остров ГМ", aliases: ["GMIsland", "GM Island"],
        category: "Особые места", mapID: 1, mapName: "Калимдор", x: 16226.2, y: 16257, z: 13.2022,
        description: "Остров ГМ в Калимдоре.",
        sourceURL: "https://raw.githubusercontent.com/azerothcore/azerothcore-wotlk/master/data/sql/base/db_world/game_tele.sql",
        nameEn: "GM Island", categoryEn: "Special places", mapNameEn: "Kalimdor", descriptionEn: "GM Island in Kalimdor.")

    static func decode(_ data: Data) -> [TeleportLocation]? {
        guard let catalog = try? JSONDecoder().decode(Self.self, from: data), catalog.schemaVersion == 1 else { return nil }
        var ids = Set<String>()
        let locations = catalog.locations.filter { $0.isValid && ids.insert($0.id).inserted }
        return locations.isEmpty ? nil : locations
    }
    static func load(bundle: Bundle = .main) -> [TeleportLocation] {
        guard let url = bundle.url(forResource: "TeleportLocations", withExtension: "json"),
              let data = try? Data(contentsOf: url), let locations = decode(data) else { return [fallback] }
        return locations
    }
}

enum TeleportCatalogError: LocalizedError {
    case invalidPoint, invalidDocument, unsupportedVersion(Int), fileTooLarge
    case unreadableExistingFile(String), externallyModified
    var errorDescription: String? {
        switch self {
        case .invalidPoint: return "The point needs a name, category, map name, map ID 0–100000 and finite coordinates within ±17000."
        case .invalidDocument: return "The saved teleport catalog is invalid or contains duplicate/conflicting IDs. The original file was kept."
        case .unsupportedVersion(let version): return "Teleport catalog version \(version) is not supported. The original file was kept."
        case .fileTooLarge: return "The saved teleport catalog exceeds the 4 MiB limit. The original file was kept."
        case .unreadableExistingFile(let detail): return "The existing teleport catalog could not be loaded. Repair or move that file, then reload before saving: " + detail
        case .externallyModified: return "The teleport catalog changed in another application. Reload it before saving; no changes were overwritten."
        }
    }
}

private struct TeleportCatalogOverlay: Codable {
    var schemaVersion = 1
    var locations: [TeleportLocation] = []
    var deletedIDs: [String] = []
    enum CodingKeys: String, CodingKey { case schemaVersion, locations, deletedIDs }
    init() {}
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        guard c.contains(.locations) || c.contains(.deletedIDs) else { throw TeleportCatalogError.invalidDocument }
        schemaVersion = try c.decodeIfPresent(Int.self, forKey: .schemaVersion) ?? 1
        locations = try c.decodeIfPresent([TeleportLocation].self, forKey: .locations) ?? []
        deletedIDs = try c.decodeIfPresent([String].self, forKey: .deletedIDs) ?? []
    }
    func validate() throws {
        guard schemaVersion == 1 else { throw TeleportCatalogError.unsupportedVersion(schemaVersion) }
        let ids = locations.map(\.id)
        guard locations.allSatisfy(\.isValid), Set(ids).count == ids.count,
              deletedIDs.allSatisfy({ !catalogTrim($0).isEmpty && $0.utf8.count <= 256 }),
              Set(deletedIDs).isDisjoint(with: ids) else { throw TeleportCatalogError.invalidDocument }
    }
}

/// Mutations are transactional: persist first, publish the merged list only
/// after a successful atomic replacement. Corrupt/external edits are never
/// silently overwritten. Use one instance on the UI's serial event thread.
final class TeleportCatalogStore {
    static let maximumFileBytes = 4 * 1024 * 1024
    let userFileURL: URL
    private let bundledLocations: [TeleportLocation]
    private let bundledIDs: Set<String>
    private var overlay = TeleportCatalogOverlay()
    private var diskData: Data?
    private(set) var locations: [TeleportLocation]
    private(set) var loadError: Error?

    init(bundledLocations: [TeleportLocation], userFileURL: URL? = nil) {
        var seen = Set<String>()
        self.bundledLocations = bundledLocations.filter { $0.isValid && seen.insert($0.id).inserted }
        bundledIDs = Set(self.bundledLocations.map(\.id))
        locations = self.bundledLocations
        self.userFileURL = userFileURL ?? Self.defaultUserFileURL()
        do { try reload() } catch { loadError = error }
    }

    static func defaultUserFileURL() -> URL {
#if os(Windows)
        let environment = ProcessInfo.processInfo.environment
        let root: URL
        if let appData = environment["APPDATA"], !appData.isEmpty {
            root = URL(fileURLWithPath: appData, isDirectory: true)
        } else if let local = environment["LOCALAPPDATA"], !local.isEmpty {
            root = URL(fileURLWithPath: local, isDirectory: true)
        } else if let profile = environment["USERPROFILE"], !profile.isEmpty {
            root = URL(fileURLWithPath: profile, isDirectory: true).appendingPathComponent("AppData/Roaming", isDirectory: true)
        } else {
            root = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("AppData/Roaming", isDirectory: true)
        }
#else
        let root = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Application Support", isDirectory: true)
#endif
        return root.appendingPathComponent("H-WoW", isDirectory: true).appendingPathComponent("teleports.json")
    }

    func reload() throws {
        do {
            let data = try readDiskData()
            let next = try data.map { try JSONDecoder().decode(TeleportCatalogOverlay.self, from: $0) } ?? TeleportCatalogOverlay()
            try next.validate()
            overlay = next; diskData = data; loadError = nil
            locations = merge(next)
        } catch {
            loadError = error
            throw error
        }
    }

    func isCustom(id: String) -> Bool { !bundledIDs.contains(id) && overlay.locations.contains { $0.id == id } }
    func isModified(id: String) -> Bool { overlay.locations.contains { $0.id == id } || overlay.deletedIDs.contains(id) }

    func upsert(_ location: TeleportLocation) throws {
        guard location.isValid else { throw TeleportCatalogError.invalidPoint }
        var next = overlay
        next.deletedIDs.removeAll { $0 == location.id }
        if let index = next.locations.firstIndex(where: { $0.id == location.id }) { next.locations[index] = location }
        else { next.locations.append(location) }
        try persist(next)
    }

    func remove(id: String) throws {
        var next = overlay
        next.locations.removeAll { $0.id == id }
        if bundledIDs.contains(id), !next.deletedIDs.contains(id) { next.deletedIDs.append(id) }
        try persist(next)
    }

    func reset(id: String) throws {
        var next = overlay
        next.locations.removeAll { $0.id == id }
        next.deletedIDs.removeAll { $0 == id }
        try persist(next)
    }

    private func merge(_ edits: TeleportCatalogOverlay) -> [TeleportLocation] {
        let deleted = Set(edits.deletedIDs)
        let overrides = Dictionary(uniqueKeysWithValues: edits.locations.map { ($0.id, $0) })
        return bundledLocations.filter { !deleted.contains($0.id) }.map { overrides[$0.id] ?? $0 }
            + edits.locations.filter { !bundledIDs.contains($0.id) && !deleted.contains($0.id) }
    }

    private func readDiskData() throws -> Data? {
        guard FileManager.default.fileExists(atPath: userFileURL.path) else { return nil }
#if os(Windows)
        // attributesOfItem asks Foundation to classify executable types through
        // SaferiIsExecutableFileType, which Wine does not implement. Bound the
        // actual read instead; no attribute/classification API is necessary.
        return try Self.readBoundedFile(at: userFileURL)
#else
        let attributes = try FileManager.default.attributesOfItem(atPath: userFileURL.path)
        if let size = attributes[.size] as? NSNumber, size.intValue > Self.maximumFileBytes { throw TeleportCatalogError.fileTooLarge }
        let data = try Data(contentsOf: userFileURL)
        guard data.count <= Self.maximumFileBytes else { throw TeleportCatalogError.fileTooLarge }
        return data
#endif
    }

    static func readBoundedFile(at url: URL) throws -> Data {
        let file = try FileHandle(forReadingFrom: url)
        defer { try? file.close() }
        var data = Data()
        while data.count <= maximumFileBytes {
            let remaining = maximumFileBytes + 1 - data.count
            guard let part = try file.read(upToCount: min(64 * 1024, remaining)), !part.isEmpty else { return data }
            data.append(part)
        }
        throw TeleportCatalogError.fileTooLarge
    }

    private func persist(_ next: TeleportCatalogOverlay) throws {
        if let error = loadError { throw TeleportCatalogError.unreadableExistingFile(error.localizedDescription) }
        try next.validate()
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        let data = try encoder.encode(next)
        guard data.count <= Self.maximumFileBytes else { throw TeleportCatalogError.fileTooLarge }
        try FileManager.default.createDirectory(at: userFileURL.deletingLastPathComponent(), withIntermediateDirectories: true)
        guard try readDiskData() == diskData else { throw TeleportCatalogError.externallyModified }
        try data.write(to: userFileURL, options: .atomic)
        overlay = next; diskData = data; locations = merge(next)
    }
}
