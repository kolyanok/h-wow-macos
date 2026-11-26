import AppKit

private struct GameProcess {
    let pid: Int32
    let title: String
    let supported: Bool
}

private struct TeleportLocation: Codable {
    static let coordinateLimit = 17_000.0
    let id: String
    let name: String
    let aliases: [String]
    let category: String
    let mapID: UInt32
    let mapName: String
    let x: Double
    let y: Double
    let z: Double
    let description: String
    let route: String?
    let sourceURL: String?
    var clientFamilies: [String]? = nil
    var unavailableReason: String? = nil

    var isValid: Bool {
        !id.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
            && !name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
            && !category.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
            && !mapName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
            && [x, y, z].allSatisfy { $0.isFinite && abs($0) <= Self.coordinateLimit }
    }

    var searchableText: String {
        ([id, name, category, mapName, description, route ?? ""] + aliases).joined(separator: " ")
    }

    func supports(clientFamily: String) -> Bool {
        (clientFamilies ?? ["forever"]).contains(clientFamily)
    }

    var unavailableNote: String? {
        guard let text = unavailableReason?.trimmingCharacters(in: .whitespacesAndNewlines), !text.isEmpty else { return nil }
        return text
    }
}

private struct TeleportCatalog: Codable {
    let schemaVersion: Int
    let locations: [TeleportLocation]

    // The previously verified preset remains available if the bundled catalog cannot be loaded.
    static let fallback = TeleportLocation(id: "gm-island", name: "Остров ГМ", aliases: ["GMIsland", "GM Island"],
        category: "Особые места", mapID: 1, mapName: "Калимдор", x: 16226.2, y: 16257, z: 13.2022,
        description: "Остров ГМ в Калимдоре.", route: nil,
        sourceURL: "https://raw.githubusercontent.com/azerothcore/azerothcore-wotlk/master/data/sql/base/db_world/game_tele.sql")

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

private struct EngineSnapshot {
    var attached = false
    var buildNumber: Int32 = 0
    var ready = false
    var active = false
    var pendingRestore = false
    var speedPendingRestore = false
    var climbReady = false
    var climbActive = false
    var climbPendingRestore = false
    var flyReady = false
    var flyActive = false
    var flyAirborne = false
    var flyPendingRestore = false
    var flyWithdrawn = false
    var teleportReady = false
    var positionGeneration: UInt64 = 0
    var busy = false
    var closing = false
    var calibrationStage = 0
    var multiplier: Float = 1
    var speed: Float = 0
    var flightSpeed: Float = 0
    var message = "Выбери запущенный WoW."
    var failed = false
}

private let scanProgress: @convention(c) (UnsafeMutableRawPointer?, UInt64) -> Void = { context, bytes in
    guard let context else { return }
    let bridge = Unmanaged<EngineBridge>.fromOpaque(context).takeUnretainedValue()
    bridge.reportProgress(bytes)
}

private final class EngineBridge {
    private let worker = DispatchQueue(label: "local.hwow.engine", qos: .userInitiated)
    private var engine = hw_engine_create()
    private var generation = 0
    private var operationInFlight = false
    private var pendingMultiplier: Float?
    private var tickInFlight = false
    private var ending = false
    private var timer: Timer?
    private var lastSnapshot = EngineSnapshot()
    private var activeGeneration = 0
    private let terminationLock = NSLock()
    private var terminationRequested = false

    var onState: ((EngineSnapshot) -> Void)?
    var onProcesses: (([GameProcess]) -> Void)?
    var onProgress: ((Double) -> Void)?

    init() {
        timer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { [weak self] _ in
            self?.monitor()
        }
    }

    private func snapshot(busy: Bool = false, failed: Bool = false) -> EngineSnapshot {
        guard let engine else {
            return EngineSnapshot(message: "Не удалось подготовить приложение.", failed: true)
        }
        return EngineSnapshot(attached: hw_engine_is_attached(engine) != 0,
                              buildNumber: hw_engine_build(engine),
                              ready: hw_engine_is_ready(engine) != 0,
                              active: hw_engine_is_active(engine) != 0,
                              pendingRestore: hw_engine_has_pending_restore(engine) != 0,
                              speedPendingRestore: hw_engine_has_speed_pending_restore(engine) != 0,
                              climbReady: hw_engine_is_climb_ready(engine) != 0,
                              climbActive: hw_engine_is_climb_active(engine) != 0,
                              climbPendingRestore: hw_engine_has_climb_pending_restore(engine) != 0,
                              flyReady: hw_engine_is_fly_ready(engine) != 0,
                              flyActive: hw_engine_is_fly_active(engine) != 0,
                              flyAirborne: hw_engine_is_fly_airborne(engine) != 0,
                              flyPendingRestore: hw_engine_has_fly_pending_restore(engine) != 0,
                              flyWithdrawn: hw_engine_fly_was_withdrawn(engine) != 0,
                              teleportReady: hw_engine_is_teleport_ready(engine) != 0,
                              positionGeneration: hw_engine_position_generation(engine),
                              busy: busy,
                              calibrationStage: Int(hw_engine_calibration_stage(engine)),
                              multiplier: hw_engine_multiplier(engine),
                              speed: hw_engine_current_speed(engine),
                              flightSpeed: hw_engine_current_flight_speed(engine),
                              message: String(cString: hw_engine_message(engine)),
                              failed: failed)
    }

    private func publish(_ value: EngineSnapshot, generation token: Int, finishes: Bool, completion: (() -> Void)? = nil) {
        DispatchQueue.main.async { [weak self] in
            guard let self, token == self.generation, !self.ending else { return }
            if finishes { self.operationInFlight = false }
            self.lastSnapshot = value
            self.onState?(value)
            completion?()
            if finishes { self.drainMultiplier() }
        }
    }

    private func begin(_ message: String) -> Int? {
        guard !ending, !operationInFlight else { return nil }
        generation += 1
        activeGeneration = generation
        operationInFlight = true
        var value = lastSnapshot
        value.busy = true
        value.failed = false
        value.message = message
        onState?(value)
        return generation
    }

    func refresh() {
        guard let token = begin("Ищу запущенный WoW…") else { return }
        worker.async { [self] in
            var records = [HWProcess](repeating: HWProcess(), count: 64)
            let count = records.withUnsafeMutableBufferPointer { buffer in
                hw_list_processes(buffer.baseAddress, Int32(buffer.count))
            }
            let processes: [GameProcess] = records.prefix(max(0, Int(count))).map { record in
                var name = record.name
                let text = withUnsafePointer(to: &name) { pointer in
                    pointer.withMemoryRebound(to: CChar.self, capacity: 128) { String(cString: $0) }
                }
                return GameProcess(pid: record.pid,
                                   title: "\(text.isEmpty ? "World of Warcraft" : text) · \(record.pid)",
                                   supported: record.supported != 0)
            }
            var value = snapshot()
            if !value.attached {
                value.message = processes.isEmpty
                    ? "Запусти WoW и нажми обновить."
                    : "Выбери WoW и нажми «Подключить»."
            }
            DispatchQueue.main.async { [weak self] in
                guard let self, token == self.generation, !self.ending else { return }
                self.onProcesses?(processes)
            }
            publish(value, generation: token, finishes: true)
        }
    }

    func connect(_ pid: Int32) {
        guard let token = begin("Подключаюсь и ищу скорость персонажа…") else { return }
        if let engine { hw_engine_reset_cancel(engine) }
        worker.async { [self] in
            guard let engine else { return }
            guard !isTerminationRequested() else { return }
            var success = hw_engine_attach(engine, pid) != 0
            if success && !isTerminationRequested() {
                success = hw_engine_discover(engine, scanProgress,
                    Unmanaged.passUnretained(self).toOpaque()) != 0
            }
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func disconnect() {
        pendingMultiplier = nil
        guard let token = begin("Возвращаю исходные настройки движения…") else { return }
        worker.async { [self] in
            guard let engine else { return }
            let success = hw_engine_detach(engine) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func retryDiscovery() {
        guard lastSnapshot.attached, !lastSnapshot.active, !lastSnapshot.climbActive, !lastSnapshot.flyActive, !lastSnapshot.pendingRestore,
              let token = begin("Повторно ищу скорость персонажа…") else { return }
        if let engine { hw_engine_reset_cancel(engine) }
        worker.async { [self] in
            guard let engine, !isTerminationRequested() else { return }
            let success = hw_engine_discover(engine, scanProgress,
                Unmanaged.passUnretained(self).toOpaque()) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func calibratePosition(x: Float, y: Float) {
        guard x.isFinite, y.isFinite, lastSnapshot.attached, lastSnapshot.calibrationStage > 0,
              !lastSnapshot.ready, !lastSnapshot.active, !lastSnapshot.climbActive, !lastSnapshot.flyActive, !lastSnapshot.pendingRestore,
              let token = begin("Проверяю координаты персонажа…") else { return }
        if let engine { hw_engine_reset_cancel(engine) }
        worker.async { [self] in
            guard let engine, !isTerminationRequested() else { return }
            let success = hw_engine_calibrate_position(engine, x, y) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func setEnabled(_ enabled: Bool, multiplier: Float) {
        pendingMultiplier = nil
        applySpeed(enabled, multiplier: multiplier)
    }

    private func applySpeed(_ enabled: Bool, multiplier: Float) {
        guard let token = begin(enabled ? "Включаю ускорение бега и полёта…" : "Возвращаю исходные скорости…") else { return }
        worker.async { [self] in
            guard let engine else { return }
            let success = enabled ? hw_engine_set_speed(engine, multiplier) != 0
                                  : hw_engine_disable(engine) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func updateMultiplier(_ value: Float) {
        guard !ending, lastSnapshot.active, !lastSnapshot.speedPendingRestore,
              value.isFinite, value >= Float(HW_SPEED_MIN_MULTIPLIER), value <= Float(HW_SPEED_MAX_MULTIPLIER) else { return }
        pendingMultiplier = value
        drainMultiplier()
    }

    private func drainMultiplier() {
        guard !ending, !operationInFlight else { return }
        guard lastSnapshot.active, !lastSnapshot.speedPendingRestore else {
            pendingMultiplier = nil
            return
        }
        guard let value = pendingMultiplier else { return }
        pendingMultiplier = nil
        guard value != lastSnapshot.multiplier else { return }
        applySpeed(true, multiplier: value)
    }

    func setClimbEnabled(_ enabled: Bool) {
        guard let token = begin(enabled ? "Включаю подъём по склонам…" : "Возвращаю обычный подъём…") else { return }
        worker.async { [self] in
            guard let engine else { return }
            let success = hw_engine_set_climb(engine, enabled ? 1 : 0) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func setFlyEnabled(_ enabled: Bool) {
        guard let token = begin(enabled ? "Включаю полёт…" : "Выключаю полёт…") else { return }
        worker.async { [self] in
            guard let engine else { return }
            let success = hw_engine_set_fly(engine, enabled ? 1 : 0) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func readPosition(completion: @escaping (HWPosition?) -> Void) {
        guard lastSnapshot.attached, lastSnapshot.ready, !lastSnapshot.pendingRestore,
              let token = begin("Считываю позицию персонажа…") else { return }
        if let engine { hw_engine_reset_cancel(engine) }
        worker.async { [self] in
            guard let engine, !isTerminationRequested() else { return }
            var position = HWPosition()
            let success = hw_engine_read_position(engine, &position) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true) {
                completion(success ? position : nil)
            }
        }
    }

    func teleport(to position: HWPosition) {
        guard lastSnapshot.attached, lastSnapshot.teleportReady, !lastSnapshot.pendingRestore,
              position.generation != 0, position.generation == lastSnapshot.positionGeneration,
              position.x.isFinite, position.y.isFinite, position.z.isFinite else { return }
        guard let token = begin("Проверяю точку и перемещаю персонажа…") else { return }
        pendingMultiplier = nil
        if let engine { hw_engine_reset_cancel(engine) }
        worker.async { [self] in
            guard let engine, !isTerminationRequested() else { return }
            var target = position
            let success = hw_engine_teleport(engine, &target) != 0
            publish(snapshot(failed: !success), generation: token, finishes: true)
        }
    }

    func reportProgress(_ bytes: UInt64) {
        let token = activeGeneration
        DispatchQueue.main.async { [weak self] in
            guard let self, token == self.generation, self.operationInFlight, !self.ending else { return }
            self.onProgress?(Double(bytes) / 1_048_576)
        }
    }

    private func monitor() {
        guard !ending, !operationInFlight, !tickInFlight, lastSnapshot.attached else { return }
        tickInFlight = true
        let token = generation
        worker.async { [self] in
            guard let engine else { return }
            let success = hw_engine_tick(engine) != 0
            let value = snapshot(failed: !success)
            DispatchQueue.main.async { [weak self] in
                guard let self else { return }
                self.tickInFlight = false
                guard token == self.generation, !self.ending, !self.operationInFlight else { return }
                self.lastSnapshot = value
                self.onState?(value)
            }
        }
    }

    func endSession(completion: @escaping (Bool, Bool) -> Void) {
        guard !ending else { return }
        pendingMultiplier = nil
        ending = true
        var closingState = lastSnapshot
        closingState.busy = true
        closingState.closing = true
        closingState.message = "Возвращаю исходные настройки движения…"
        onState?(closingState)
        terminationLock.lock()
        terminationRequested = true
        terminationLock.unlock()
        generation += 1
        timer?.invalidate()
        if let engine { hw_engine_cancel(engine) }
        worker.async { [self] in
            var success = true
            var flyPending = false
            if let engine {
                success = hw_engine_detach(engine) != 0
                flyPending = hw_engine_has_fly_pending_restore(engine) != 0
            }
            DispatchQueue.main.async { completion(success, flyPending) }
        }
    }

    func remainOpen() {
        ending = false
        terminationLock.lock()
        terminationRequested = false
        terminationLock.unlock()
        operationInFlight = false
        tickInFlight = false
        timer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { [weak self] _ in self?.monitor() }
        let token = generation
        worker.async { [self] in publish(snapshot(failed: true), generation: token, finishes: true) }
    }

    private func isTerminationRequested() -> Bool {
        terminationLock.lock()
        defer { terminationLock.unlock() }
        return terminationRequested
    }
}

private final class CardView: NSView {
    init() {
        super.init(frame: .zero)
        wantsLayer = true
        layer?.backgroundColor = NSColor(calibratedWhite: 0.13, alpha: 1).cgColor
        layer?.cornerRadius = 16
        layer?.borderWidth = 1
        layer?.borderColor = NSColor(calibratedWhite: 0.22, alpha: 1).cgColor
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
}

private final class ScrollDocumentView: NSView {
    override var isFlipped: Bool { true }
}

private final class SpeedWindowController: NSWindowController, NSWindowDelegate, NSSearchFieldDelegate, NSTableViewDataSource, NSTableViewDelegate {
    private static let multiplierValues: [Float] = [1.25, 1.5, 2, 3, 5, 10]
    private let bridge: EngineBridge
    private let locationCatalog: [TeleportLocation]
    private let processes = NSPopUpButton(frame: .zero, pullsDown: false)
    private let refreshButton = NSButton(image: NSImage(systemSymbolName: "arrow.clockwise", accessibilityDescription: "Обновить список")!, target: nil, action: nil)
    private let connectButton = NSButton(title: "Подключить", target: nil, action: nil)
    private let retryButton = NSButton(title: "Повторить поиск", target: nil, action: nil)
    private let calibrationCard = CardView()
    private let calibrationTitle = NSTextField(labelWithString: "Определение персонажа · шаг 1 из 2")
    private let calibrationInstruction = NSTextField(wrappingLabelWithString: "Стоя на месте, введи команду в чат игры и перенеси X и Y в поля ниже.")
    private let coordinateX = NSTextField(string: "")
    private let coordinateY = NSTextField(string: "")
    private let calibrateButton = NSButton(title: "Проверить координаты", target: nil, action: nil)
    private let speedSwitch = NSSwitch()
    private let climbSwitch = NSSwitch()
    private let climbLabel = NSTextField(wrappingLabelWithString: "Экспериментальный режим для крутых склонов.")
    private let flySwitch = NSSwitch()
    private let flyLabel = NSTextField(wrappingLabelWithString: "Экспериментальный режим полёта.")
    private let slider = NSSlider(value: 2, minValue: Double(HW_SPEED_MIN_MULTIPLIER), maxValue: Double(HW_SPEED_MAX_MULTIPLIER), target: nil, action: nil)
    private let presets = NSSegmentedControl()
    private let multiplierInput = NSTextField(string: "2,00")
    private let multiplierHint = NSTextField(labelWithString: "")
    private let multiplierLabel = NSTextField(labelWithString: "2,00×")
    private let speedLabel = NSTextField(wrappingLabelWithString: "Подключись к персонажу, чтобы включить скорость.")
    private let stateLabel = NSTextField(labelWithString: "НЕ ПОДКЛЮЧЕНО")
    private let statusLabel = NSTextField(wrappingLabelWithString: "Выбери запущенный WoW.")
    private let buildBadge = NSTextField(labelWithString: "FOREVER / MIDNIGHT · ПРОТОТИП")
    private let progress = NSProgressIndicator()
    private let speedCard = CardView()
    private let climbCard = CardView()
    private let flyCard = CardView()
    private let teleportCard = CardView()
    private let readPositionButton = NSButton(title: "Считать позицию", target: nil, action: nil)
    private let currentPositionLabel = NSTextField(wrappingLabelWithString: "X — · Y — · Z —")
    private let teleportStatus = NSTextField(wrappingLabelWithString: "Точки текущего подключения. Телепорт пока недоступен.")
    private let teleportDisclosure = NSButton(title: "Точка назначения и сохранённые точки", target: nil, action: nil)
    private let teleportDetails = NSStackView()
    private let teleportX = NSTextField(string: "")
    private let teleportY = NSTextField(string: "")
    private let teleportZ = NSTextField(string: "")
    private let teleportButton = NSButton(title: "Телепорт по XYZ", target: nil, action: nil)
    private let catalogSearch = NSSearchField()
    private let catalogCategory = NSPopUpButton(frame: .zero, pullsDown: false)
    private let catalogMap = NSPopUpButton(frame: .zero, pullsDown: false)
    private let catalogTable = NSTableView()
    private let catalogCount = NSTextField(wrappingLabelWithString: "")
    private let catalogTitle = NSTextField(wrappingLabelWithString: "")
    private let catalogDescription = NSTextField(wrappingLabelWithString: "")
    private let catalogRoute = NSTextField(wrappingLabelWithString: "")
    private let catalogHint = NSTextField(wrappingLabelWithString: "")
    private let catalogFillButton = NSButton(title: "Подставить", target: nil, action: nil)
    private var filteredLocations: [TeleportLocation] = []
    private var catalogMaps: [(id: UInt32, name: String)] = []
    private var configuredCatalogFamily: String?
    private var appliedCatalogID: String?
    private var savedPointLabels: [NSTextField] = []
    private var savePointButtons: [NSButton] = []
    private var goPointButtons: [NSButton] = []
    private var currentPosition: HWPosition?
    private var savedPoints = [HWPosition?](repeating: nil, count: 3)
    private var choices: [GameProcess] = []
    private var state = EngineSnapshot()
    private var selectedMultiplier: Float = 2
    private var isEditingMultiplier = false
    private var delayedMultiplier: DispatchWorkItem?
    private let accent = NSColor(calibratedRed: 0.95, green: 0.73, blue: 0.34, alpha: 1)

    init(bridge: EngineBridge, catalog: [TeleportLocation]? = nil) {
        self.bridge = bridge
        self.locationCatalog = catalog ?? TeleportCatalog.load()
        let availableHeight = (NSScreen.main?.visibleFrame.height ?? 900) - 50
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 520, height: max(360, min(800, availableHeight))),
                              styleMask: [.titled, .closable, .miniaturizable], backing: .buffered, defer: false)
        window.title = "H-WoW Local"
        window.isReleasedWhenClosed = false
        window.appearance = NSAppearance(named: .darkAqua)
        window.backgroundColor = NSColor(calibratedWhite: 0.085, alpha: 1)
        super.init(window: window)
        window.delegate = self
        buildLayout()
        bridge.onProcesses = { [weak self] in self?.renderProcesses($0) }
        bridge.onState = { [weak self] in self?.render($0) }
        bridge.onProgress = { [weak self] mib in
            self?.statusLabel.stringValue = "Ищу скорость персонажа…  \(Int(mib)) МБ проверено"
        }
        render(state)
        window.center()
    }

    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    private func label(_ text: String, size: CGFloat = 13, weight: NSFont.Weight = .regular,
                       color: NSColor = .labelColor) -> NSTextField {
        let field = NSTextField(labelWithString: text)
        field.font = .systemFont(ofSize: size, weight: weight)
        field.textColor = color
        return field
    }

    private func column(_ views: [NSView], spacing: CGFloat) -> NSStackView {
        let stack = NSStackView(views: views)
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = spacing
        return stack
    }

    private func row(_ views: [NSView], spacing: CGFloat = 8) -> NSStackView {
        let stack = NSStackView(views: views)
        stack.orientation = .horizontal
        stack.alignment = .centerY
        stack.spacing = spacing
        return stack
    }

    private func fill(_ child: NSView, in parent: NSView, inset: CGFloat) {
        child.translatesAutoresizingMaskIntoConstraints = false
        parent.addSubview(child)
        NSLayoutConstraint.activate([
            child.leadingAnchor.constraint(equalTo: parent.leadingAnchor, constant: inset),
            child.trailingAnchor.constraint(equalTo: parent.trailingAnchor, constant: -inset),
            child.topAnchor.constraint(equalTo: parent.topAnchor, constant: inset),
            child.bottomAnchor.constraint(equalTo: parent.bottomAnchor, constant: -inset)
        ])
    }

    private func buildLayout() {
        guard let content = window?.contentView else { return }
        let symbol = NSImageView(image: NSImage(systemSymbolName: "bolt.shield.fill", accessibilityDescription: nil)!)
        symbol.contentTintColor = accent
        symbol.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 34, weight: .medium)
        let title = label("H-WoW Local", size: 27, weight: .bold)
        let subtitle = label("Движение под твоим контролем", size: 13, color: .secondaryLabelColor)
        let heading = row([symbol, column([title, subtitle], spacing: 4)], spacing: 14)
        buildBadge.font = .systemFont(ofSize: 10, weight: .semibold)
        buildBadge.textColor = accent
        buildBadge.setAccessibilityIdentifier("build-badge")

        let gameCard = CardView()
        processes.setAccessibilityIdentifier("process-picker")
        processes.toolTip = "Запущенные экземпляры World of Warcraft"
        processes.target = self
        processes.action = #selector(selectionChanged)
        processes.controlSize = .large
        processes.translatesAutoresizingMaskIntoConstraints = false
        processes.widthAnchor.constraint(equalToConstant: 265).isActive = true
        refreshButton.bezelStyle = .texturedRounded
        refreshButton.target = self
        refreshButton.action = #selector(refresh)
        refreshButton.setAccessibilityIdentifier("refresh-processes")
        refreshButton.widthAnchor.constraint(equalToConstant: 32).isActive = true
        connectButton.bezelStyle = .rounded
        connectButton.controlSize = .large
        connectButton.target = self
        connectButton.action = #selector(connectOrDisconnect)
        connectButton.setAccessibilityIdentifier("connect-game")
        connectButton.keyEquivalent = "\r"
        connectButton.widthAnchor.constraint(equalToConstant: 105).isActive = true
        retryButton.bezelStyle = .rounded
        retryButton.target = self
        retryButton.action = #selector(retrySearch)
        retryButton.setAccessibilityIdentifier("retry-speed-search")
        retryButton.isHidden = true
        stateLabel.font = .systemFont(ofSize: 10, weight: .semibold)
        stateLabel.textColor = .secondaryLabelColor
        stateLabel.setAccessibilityIdentifier("connection-state")
        let gameSpacer = NSView()
        gameSpacer.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let gameHeading = row([label("Клиент игры", size: 14, weight: .semibold), gameSpacer, stateLabel])
        gameHeading.widthAnchor.constraint(equalToConstant: 428).isActive = true
        let gameContent = column([gameHeading, row([processes, refreshButton, connectButton]), retryButton], spacing: 12)
        gameContent.detachesHiddenViews = true
        fill(gameContent, in: gameCard, inset: 18)

        calibrationCard.isHidden = true
        calibrationCard.setAccessibilityIdentifier("coordinate-calibration")
        calibrationTitle.font = .systemFont(ofSize: 14, weight: .semibold)
        calibrationInstruction.font = .systemFont(ofSize: 12)
        calibrationInstruction.textColor = .secondaryLabelColor
        calibrationInstruction.maximumNumberOfLines = 3
        let coordinateCommand = label("/dump {UnitPosition(\"player\")}", size: 12, weight: .medium, color: accent)
        coordinateCommand.font = .monospacedSystemFont(ofSize: 12, weight: .medium)
        coordinateCommand.isSelectable = true
        coordinateCommand.setAccessibilityIdentifier("coordinate-command")
        coordinateX.placeholderString = "X"
        coordinateY.placeholderString = "Y"
        coordinateX.setAccessibilityLabel("Координата X")
        coordinateY.setAccessibilityLabel("Координата Y")
        coordinateX.setAccessibilityIdentifier("coordinate-x")
        coordinateY.setAccessibilityIdentifier("coordinate-y")
        for field in [coordinateX, coordinateY] {
            field.delegate = self
            field.controlSize = .large
            field.font = .monospacedDigitSystemFont(ofSize: 12, weight: .regular)
            field.translatesAutoresizingMaskIntoConstraints = false
            field.widthAnchor.constraint(equalToConstant: 190).isActive = true
        }
        calibrateButton.bezelStyle = .rounded
        calibrateButton.target = self
        calibrateButton.action = #selector(checkCoordinates)
        calibrateButton.setAccessibilityIdentifier("calibrate-position")
        let coordinateFields = row([label("X"), coordinateX, label("Y"), coordinateY], spacing: 6)
        let calibrationContent = column([calibrationTitle, calibrationInstruction, coordinateCommand,
                                         coordinateFields, calibrateButton], spacing: 9)
        fill(calibrationContent, in: calibrationCard, inset: 18)
        calibrationInstruction.translatesAutoresizingMaskIntoConstraints = false
        calibrationInstruction.widthAnchor.constraint(equalTo: calibrationCard.widthAnchor, constant: -36).isActive = true

        speedSwitch.target = self
        speedSwitch.action = #selector(toggleSpeed)
        speedSwitch.setAccessibilityLabel("Скорость бега и полёта")
        speedSwitch.setAccessibilityIdentifier("speed-toggle")
        let spacer = NSView()
        spacer.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let toggleRow = row([label("Скорость бега и полёта", size: 17, weight: .semibold), spacer, speedSwitch])
        multiplierLabel.font = .monospacedDigitSystemFont(ofSize: 39, weight: .medium)
        multiplierLabel.textColor = accent
        multiplierLabel.setAccessibilityIdentifier("speed-multiplier")
        speedLabel.font = .systemFont(ofSize: 11)
        speedLabel.textColor = .secondaryLabelColor
        speedLabel.maximumNumberOfLines = 2
        speedLabel.lineBreakMode = .byWordWrapping
        speedLabel.setAccessibilityIdentifier("speed-readout")
        slider.target = self
        slider.action = #selector(sliderChanged)
        slider.isContinuous = true
        slider.numberOfTickMarks = 10
        slider.setAccessibilityLabel("Множитель скорости")
        slider.setAccessibilityIdentifier("speed-slider")
        presets.segmentCount = Self.multiplierValues.count
        presets.trackingMode = .selectOne
        for (index, value) in Self.multiplierValues.enumerated() {
            presets.setLabel(String(format: "%g×", Double(value)).replacingOccurrences(of: ".", with: ","), forSegment: index)
        }
        presets.selectedSegment = Self.multiplierValues.firstIndex(of: selectedMultiplier) ?? -1
        presets.target = self
        presets.action = #selector(presetChanged)
        presets.setAccessibilityIdentifier("speed-presets")
        presets.segmentStyle = .rounded
        presets.font = .systemFont(ofSize: 11)
        presets.segmentDistribution = .fill
        multiplierInput.delegate = self
        multiplierInput.font = .monospacedDigitSystemFont(ofSize: 12, weight: .medium)
        multiplierInput.alignment = .right
        multiplierInput.controlSize = .small
        multiplierInput.setAccessibilityLabel("Свой множитель скорости")
        multiplierInput.setAccessibilityIdentifier("speed-value-input")
        multiplierInput.widthAnchor.constraint(equalToConstant: 68).isActive = true
        multiplierHint.font = .systemFont(ofSize: 10)
        multiplierHint.textColor = .secondaryLabelColor
        multiplierHint.setAccessibilityIdentifier("speed-value-hint")
        let inputSpacer = NSView()
        inputSpacer.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let inputRow = row([label("Свой множитель", size: 11), multiplierInput, label("×", size: 12), inputSpacer, multiplierHint], spacing: 6)
        let speedHelp = NSTextField(wrappingLabelWithString: "Бег и полёт вперёд. После смены множителя отпусти клавиши движения и начни двигаться снова.")
        speedHelp.font = .systemFont(ofSize: 10)
        speedHelp.textColor = .secondaryLabelColor
        speedHelp.maximumNumberOfLines = 3
        speedHelp.setAccessibilityIdentifier("speed-help")
        let details = column([multiplierLabel, speedLabel], spacing: 5)
        let speedContent = column([toggleRow, details, slider, presets, inputRow, speedHelp], spacing: 11)
        fill(speedContent, in: speedCard, inset: 18)

        climbSwitch.target = self
        climbSwitch.action = #selector(toggleClimb)
        climbSwitch.setAccessibilityLabel("Подъём по склонам")
        climbSwitch.setAccessibilityIdentifier("climb-toggle")
        let climbSpacer = NSView()
        climbSpacer.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let climbToggleRow = row([label("Подъём по склонам", size: 17, weight: .semibold), climbSpacer, climbSwitch])
        climbLabel.font = .systemFont(ofSize: 11)
        climbLabel.textColor = .secondaryLabelColor
        climbLabel.maximumNumberOfLines = 3
        climbLabel.setAccessibilityIdentifier("climb-status")
        let climbContent = column([climbToggleRow, climbLabel], spacing: 8)
        fill(climbContent, in: climbCard, inset: 18)

        flySwitch.target = self
        flySwitch.action = #selector(toggleFly)
        flySwitch.setAccessibilityLabel("Полёт")
        flySwitch.setAccessibilityIdentifier("fly-toggle")
        let flySpacer = NSView()
        flySpacer.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let flyToggleRow = row([label("Полёт · пробный", size: 17, weight: .semibold), flySpacer, flySwitch])
        flyLabel.font = .systemFont(ofSize: 11)
        flyLabel.textColor = .secondaryLabelColor
        flyLabel.maximumNumberOfLines = 3
        flyLabel.setAccessibilityIdentifier("fly-status")
        let flyContent = column([flyToggleRow, flyLabel], spacing: 8)
        fill(flyContent, in: flyCard, inset: 18)

        buildTeleportCard()

        progress.style = .spinning
        progress.controlSize = .small
        progress.isDisplayedWhenStopped = false
        progress.widthAnchor.constraint(equalToConstant: 16).isActive = true
        progress.heightAnchor.constraint(equalToConstant: 16).isActive = true
        statusLabel.font = .systemFont(ofSize: 12)
        statusLabel.textColor = .secondaryLabelColor
        statusLabel.maximumNumberOfLines = 3
        statusLabel.setAccessibilityIdentifier("app-status")
        let status = row([progress, statusLabel], spacing: 9)
        let note = label("Войди в мир пешком, без временных ускорений.\nПри отключении возвращаются исходные настройки\nскорости, подъёма и полёта.", size: 11, color: .tertiaryLabelColor)
        note.maximumNumberOfLines = 3
        let root = column([heading, buildBadge, gameCard, calibrationCard, speedCard, climbCard, flyCard, teleportCard, status, note], spacing: 13)
        root.detachesHiddenViews = true
        root.translatesAutoresizingMaskIntoConstraints = false
        let scroll = NSScrollView()
        scroll.translatesAutoresizingMaskIntoConstraints = false
        scroll.drawsBackground = false
        scroll.contentView.drawsBackground = false
        scroll.hasVerticalScroller = true
        scroll.hasHorizontalScroller = false
        scroll.autohidesScrollers = true
        scroll.scrollerStyle = .overlay
        scroll.setAccessibilityIdentifier("controls-scroll")
        content.addSubview(scroll)
        let document = ScrollDocumentView()
        document.translatesAutoresizingMaskIntoConstraints = false
        scroll.documentView = document
        document.addSubview(root)
        NSLayoutConstraint.activate([
            scroll.topAnchor.constraint(equalTo: content.topAnchor),
            scroll.leadingAnchor.constraint(equalTo: content.leadingAnchor),
            scroll.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            scroll.bottomAnchor.constraint(equalTo: content.bottomAnchor),
            document.widthAnchor.constraint(equalTo: scroll.contentView.widthAnchor),
            root.topAnchor.constraint(equalTo: document.topAnchor, constant: 25),
            root.leadingAnchor.constraint(equalTo: document.leadingAnchor, constant: 28),
            root.trailingAnchor.constraint(equalTo: document.trailingAnchor, constant: -28),
            root.bottomAnchor.constraint(equalTo: document.bottomAnchor, constant: -22)
        ])
        for view in [gameCard, calibrationCard, speedCard, climbCard, flyCard, teleportCard, status, toggleRow, slider, presets, inputRow, speedLabel, speedHelp, climbToggleRow, climbLabel, flyToggleRow, flyLabel] {
            view.translatesAutoresizingMaskIntoConstraints = false
            view.widthAnchor.constraint(equalTo: root.widthAnchor).isActive = (view === gameCard || view === calibrationCard || view === speedCard || view === climbCard || view === flyCard || view === teleportCard || view === status)
        }
        for view in [toggleRow, slider, presets, inputRow, speedLabel, speedHelp] {
            view.widthAnchor.constraint(equalTo: speedCard.widthAnchor, constant: -36).isActive = true
        }
        for view in [climbToggleRow, climbLabel] {
            view.widthAnchor.constraint(equalTo: climbCard.widthAnchor, constant: -36).isActive = true
        }
        for view in [flyToggleRow, flyLabel] {
            view.widthAnchor.constraint(equalTo: flyCard.widthAnchor, constant: -36).isActive = true
        }
    }

    private func buildTeleportCard() {
        teleportCard.setAccessibilityIdentifier("teleport-card")
        readPositionButton.bezelStyle = .rounded
        readPositionButton.controlSize = .small
        readPositionButton.target = self
        readPositionButton.action = #selector(readCurrentPosition)
        readPositionButton.setAccessibilityIdentifier("read-position")
        let spacer = NSView()
        spacer.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let heading = row([label("Телепорт · пробный", size: 17, weight: .semibold), spacer, readPositionButton])
        currentPositionLabel.font = .monospacedDigitSystemFont(ofSize: 11, weight: .regular)
        currentPositionLabel.textColor = .secondaryLabelColor
        currentPositionLabel.maximumNumberOfLines = 2
        currentPositionLabel.isSelectable = true
        currentPositionLabel.setAccessibilityIdentifier("current-position")
        teleportStatus.font = .systemFont(ofSize: 11)
        teleportStatus.textColor = .secondaryLabelColor
        teleportStatus.maximumNumberOfLines = 3
        teleportStatus.setAccessibilityIdentifier("teleport-status")
        teleportDisclosure.bezelStyle = .inline
        teleportDisclosure.isBordered = false
        teleportDisclosure.alignment = .left
        teleportDisclosure.font = .systemFont(ofSize: 11)
        teleportDisclosure.image = NSImage(systemSymbolName: "chevron.right", accessibilityDescription: nil)
        teleportDisclosure.imagePosition = .imageLeading
        teleportDisclosure.target = self
        teleportDisclosure.action = #selector(toggleTeleportDetails)
        teleportDisclosure.setAccessibilityIdentifier("teleport-disclosure")
        let axes = ["X", "Y", "Z"]
        let fields = [teleportX, teleportY, teleportZ]
        for (index, field) in fields.enumerated() {
            field.delegate = self
            field.font = .monospacedDigitSystemFont(ofSize: 11, weight: .regular)
            field.controlSize = .small
            field.placeholderString = axes[index]
            field.setAccessibilityLabel("Точка назначения, \(axes[index])")
            field.setAccessibilityIdentifier("teleport-\(axes[index].lowercased())")
            field.target = self
            field.action = #selector(teleportFieldsEdited)
            field.translatesAutoresizingMaskIntoConstraints = false
            field.widthAnchor.constraint(equalToConstant: 132).isActive = true
        }
        let destination = row(zip(axes, fields).map { axis, field in column([label(axis, size: 11), field], spacing: 4) }, spacing: 16)
        teleportButton.bezelStyle = .rounded
        teleportButton.controlSize = .small
        teleportButton.target = self
        teleportButton.action = #selector(teleportToCoordinates)
        teleportButton.setAccessibilityIdentifier("teleport-button")
        teleportDetails.orientation = .vertical
        teleportDetails.alignment = .leading
        teleportDetails.spacing = 12
        let catalogView = buildLocationCatalog()
        teleportDetails.addArrangedSubview(catalogView)
        teleportDetails.addArrangedSubview(destination)
        teleportDetails.addArrangedSubview(teleportButton)
        var fullWidthViews: [NSView] = [heading, currentPositionLabel, teleportStatus, teleportDisclosure, teleportDetails, catalogView, destination]
        for index in 0..<3 {
            let pointLabel = NSTextField(wrappingLabelWithString: "Точка \(index + 1) · пусто")
            pointLabel.font = .monospacedDigitSystemFont(ofSize: 10, weight: .regular)
            pointLabel.textColor = .secondaryLabelColor
            pointLabel.maximumNumberOfLines = 3
            pointLabel.setAccessibilityIdentifier("saved-point-\(index + 1)")
            let save = NSButton(title: "Сохранить", target: self, action: #selector(saveSessionPoint(_:)))
            let go = NSButton(title: "Перейти", target: self, action: #selector(goToSessionPoint(_:)))
            for button in [save, go] {
                button.tag = index
                button.bezelStyle = .rounded
                button.controlSize = .small
                button.font = .systemFont(ofSize: 11)
                button.translatesAutoresizingMaskIntoConstraints = false
            }
            save.setAccessibilityIdentifier("save-point-\(index + 1)")
            go.setAccessibilityIdentifier("go-point-\(index + 1)")
            save.widthAnchor.constraint(equalToConstant: 82).isActive = true
            go.widthAnchor.constraint(equalToConstant: 74).isActive = true
            pointLabel.translatesAutoresizingMaskIntoConstraints = false
            pointLabel.widthAnchor.constraint(equalToConstant: 256).isActive = true
            let pointRow = row([pointLabel, save, go], spacing: 8)
            teleportDetails.addArrangedSubview(pointRow)
            fullWidthViews.append(pointRow)
            savedPointLabels.append(pointLabel)
            savePointButtons.append(save)
            goPointButtons.append(go)
        }
        let sessionNote = NSTextField(wrappingLabelWithString: "Точки не сохраняются после закрытия приложения.")
        sessionNote.font = .systemFont(ofSize: 10)
        sessionNote.textColor = .tertiaryLabelColor
        sessionNote.maximumNumberOfLines = 2
        teleportDetails.addArrangedSubview(sessionNote)
        fullWidthViews.append(sessionNote)
        teleportDetails.isHidden = true
        let content = column([heading, currentPositionLabel, teleportStatus, teleportDisclosure, teleportDetails], spacing: 11)
        content.detachesHiddenViews = true
        fill(content, in: teleportCard, inset: 18)
        for view in fullWidthViews {
            view.translatesAutoresizingMaskIntoConstraints = false
            view.widthAnchor.constraint(equalTo: teleportCard.widthAnchor, constant: -36).isActive = true
        }
    }

    private func buildLocationCatalog() -> NSView {
        catalogSearch.placeholderString = "Поиск места: русское или английское название"
        catalogSearch.font = .systemFont(ofSize: 11)
        catalogSearch.controlSize = .small
        catalogSearch.sendsSearchStringImmediately = true
        catalogSearch.delegate = self
        catalogSearch.target = self
        catalogSearch.action = #selector(catalogFilterChanged)
        catalogSearch.setAccessibilityIdentifier("teleport-location-search")
        for popup in [catalogCategory, catalogMap] {
            popup.controlSize = .small
            popup.font = .systemFont(ofSize: 11)
            popup.target = self
            popup.action = #selector(catalogFilterChanged)
            popup.translatesAutoresizingMaskIntoConstraints = false
        }
        catalogCategory.setAccessibilityLabel("Категория мест")
        catalogCategory.setAccessibilityIdentifier("teleport-category")
        catalogMap.setAccessibilityLabel("Карта мест")
        catalogMap.setAccessibilityIdentifier("teleport-map-filter")
        catalogCategory.widthAnchor.constraint(equalToConstant: 204).isActive = true
        catalogMap.widthAnchor.constraint(equalToConstant: 214).isActive = true
        let filters = row([catalogCategory, catalogMap], spacing: 10)
        let nameColumn = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("location"))
        nameColumn.title = "Место"
        nameColumn.width = 260
        nameColumn.minWidth = 200
        let mapColumn = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("map"))
        mapColumn.title = "Карта"
        mapColumn.width = 148
        mapColumn.minWidth = 100
        catalogTable.addTableColumn(nameColumn)
        catalogTable.addTableColumn(mapColumn)
        catalogTable.columnAutoresizingStyle = .lastColumnOnlyAutoresizingStyle
        catalogTable.dataSource = self
        catalogTable.delegate = self
        catalogTable.rowHeight = 24
        catalogTable.intercellSpacing = NSSize(width: 8, height: 3)
        catalogTable.backgroundColor = .clear
        catalogTable.allowsMultipleSelection = false
        catalogTable.allowsEmptySelection = true
        catalogTable.autoresizingMask = [.width]
        catalogTable.frame = NSRect(x: 0, y: 0, width: 428, height: 172)
        catalogTable.setAccessibilityLabel("Каталог мест")
        catalogTable.setAccessibilityIdentifier("teleport-location-list")
        let list = NSScrollView()
        list.borderType = .bezelBorder
        list.drawsBackground = false
        list.hasVerticalScroller = true
        list.hasHorizontalScroller = false
        list.autohidesScrollers = true
        list.scrollerStyle = .overlay
        list.documentView = catalogTable
        list.translatesAutoresizingMaskIntoConstraints = false
        list.heightAnchor.constraint(equalToConstant: 172).isActive = true
        catalogCount.font = .systemFont(ofSize: 10)
        catalogCount.textColor = .secondaryLabelColor
        catalogCount.maximumNumberOfLines = 2
        catalogCount.setAccessibilityIdentifier("teleport-location-count")
        catalogTitle.font = .systemFont(ofSize: 12, weight: .semibold)
        catalogTitle.maximumNumberOfLines = 2
        catalogTitle.setAccessibilityIdentifier("teleport-location-title")
        catalogDescription.font = .systemFont(ofSize: 10)
        catalogDescription.textColor = .secondaryLabelColor
        catalogDescription.maximumNumberOfLines = 4
        catalogDescription.setAccessibilityIdentifier("teleport-location-description")
        catalogRoute.font = .systemFont(ofSize: 10)
        catalogRoute.textColor = accent
        catalogRoute.maximumNumberOfLines = 4
        catalogRoute.setAccessibilityIdentifier("teleport-location-route")
        catalogHint.font = .systemFont(ofSize: 10)
        catalogHint.textColor = .secondaryLabelColor
        catalogHint.maximumNumberOfLines = 5
        catalogHint.setAccessibilityIdentifier("teleport-location-hint")
        catalogHint.translatesAutoresizingMaskIntoConstraints = false
        catalogHint.widthAnchor.constraint(equalToConstant: 320).isActive = true
        catalogFillButton.bezelStyle = .rounded
        catalogFillButton.controlSize = .small
        catalogFillButton.target = self
        catalogFillButton.action = #selector(fillCatalogLocation)
        catalogFillButton.setAccessibilityIdentifier("teleport-location-fill")
        catalogFillButton.translatesAutoresizingMaskIntoConstraints = false
        catalogFillButton.widthAnchor.constraint(equalToConstant: 100).isActive = true
        let fillRow = row([catalogHint, catalogFillButton], spacing: 8)
        let content = column([catalogSearch, filters, list, catalogCount, catalogTitle, catalogDescription, catalogRoute, fillRow], spacing: 8)
        content.detachesHiddenViews = true
        content.setAccessibilityIdentifier("teleport-catalog")
        for view in [catalogSearch, filters, list, catalogCount, catalogTitle, catalogDescription, catalogRoute, fillRow] {
            view.translatesAutoresizingMaskIntoConstraints = false
            view.widthAnchor.constraint(equalTo: content.widthAnchor).isActive = true
        }
        configureCatalogFilters()
        return content
    }

    private var catalogPosition: HWPosition? {
        guard let position = currentPosition, position.generation != 0,
              position.generation == state.positionGeneration else { return nil }
        return position
    }

    private var catalogClientFamily: String {
        if state.buildNumber > 0 { return state.buildNumber == 68974 ? "midnight" : "forever" }
        if choices.indices.contains(processes.indexOfSelectedItem),
           choices[processes.indexOfSelectedItem].title.localizedCaseInsensitiveContains("Midnight") { return "midnight" }
        return "forever"
    }

    private var availableCatalogLocations: [TeleportLocation] {
        locationCatalog.filter { $0.supports(clientFamily: catalogClientFamily) }
    }

    private var catalogAvailableForClient: Bool { !availableCatalogLocations.isEmpty }

    private func configureCatalogFilters() {
        guard configuredCatalogFamily != catalogClientFamily else { return }
        configuredCatalogFamily = catalogClientFamily
        appliedCatalogID = nil
        catalogSearch.stringValue = ""
        catalogTable.deselectAll(nil)
        let locations = availableCatalogLocations
        catalogCategory.removeAllItems()
        catalogCategory.addItem(withTitle: "Все категории")
        catalogCategory.addItems(withTitles: Array(Set(locations.map(\.category))).sorted { $0.localizedStandardCompare($1) == .orderedAscending })
        var maps: [UInt32: String] = [:]
        for location in locations where maps[location.mapID] == nil { maps[location.mapID] = location.mapName }
        catalogMaps = maps.map { (id: $0.key, name: $0.value) }.sorted { $0.id < $1.id }
        catalogMap.removeAllItems()
        catalogMap.addItems(withTitles: ["Все карты", "Текущая карта"] + catalogMaps.map { "\($0.name) (\($0.id))" })
        applyCatalogFilters()
    }

    private var selectedCatalogLocation: TeleportLocation? {
        guard catalogAvailableForClient else { return nil }
        let index = catalogTable.selectedRow
        guard filteredLocations.indices.contains(index) else { return nil }
        let location = filteredLocations[index]
        return location.supports(clientFamily: catalogClientFamily) ? location : nil
    }

    private func searchable(_ text: String) -> String {
        text.folding(options: [.caseInsensitive, .diacriticInsensitive, .widthInsensitive], locale: .current)
    }

    @objc private func catalogFilterChanged() {
        applyCatalogFilters()
    }

    private func applyCatalogFilters() {
        let previousID = selectedCatalogLocation?.id
        let terms = searchable(catalogSearch.stringValue).split(whereSeparator: \.isWhitespace).map(String.init)
        let category = catalogCategory.indexOfSelectedItem > 0 ? catalogCategory.titleOfSelectedItem : nil
        let currentMapOnly = catalogMap.indexOfSelectedItem == 1
        let mapIndex = catalogMap.indexOfSelectedItem - 2
        let mapID = currentMapOnly ? catalogPosition?.mapID
            : catalogMaps.indices.contains(mapIndex) ? catalogMaps[mapIndex].id : nil
        let availableLocations = availableCatalogLocations
        filteredLocations = availableLocations.filter { location in
            if currentMapOnly && mapID == nil { return false }
            if let category, location.category != category { return false }
            if let mapID, location.mapID != mapID { return false }
            let text = searchable(location.searchableText)
            return terms.allSatisfy { text.contains($0) }
        }
        catalogTable.reloadData()
        if let index = filteredLocations.firstIndex(where: { $0.id == previousID }) ?? (filteredLocations.isEmpty ? nil : 0) {
            catalogTable.selectRowIndexes(IndexSet(integer: index), byExtendingSelection: false)
        } else {
            catalogTable.deselectAll(nil)
        }
        catalogCount.stringValue = catalogAvailableForClient
            ? "\(filteredLocations.count) из \(availableLocations.count) мест"
            : "0 готовых мест для \(catalogClientFamily == "midnight" ? "Midnight" : "Forever")"
        if catalogAvailableForClient && currentMapOnly && catalogPosition == nil {
            catalogCount.stringValue += " · сначала считай текущую позицию"
        }
        updateCatalogSelection()
    }

    func numberOfRows(in tableView: NSTableView) -> Int {
        filteredLocations.count
    }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row index: Int) -> NSView? {
        guard filteredLocations.indices.contains(index), let tableColumn else { return nil }
        let identifier = NSUserInterfaceItemIdentifier(tableColumn.identifier.rawValue + "-cell")
        let cell: NSTableCellView
        if let reused = tableView.makeView(withIdentifier: identifier, owner: self) as? NSTableCellView {
            cell = reused
        } else {
            cell = NSTableCellView()
            cell.identifier = identifier
            let text = NSTextField(labelWithString: "")
            text.font = .systemFont(ofSize: 11)
            text.lineBreakMode = .byTruncatingTail
            text.translatesAutoresizingMaskIntoConstraints = false
            cell.addSubview(text)
            cell.textField = text
            NSLayoutConstraint.activate([
                text.leadingAnchor.constraint(equalTo: cell.leadingAnchor, constant: 3),
                text.trailingAnchor.constraint(equalTo: cell.trailingAnchor, constant: -3),
                text.centerYAnchor.constraint(equalTo: cell.centerYAnchor)
            ])
        }
        let location = filteredLocations[index]
        let value = tableColumn.identifier.rawValue == "map" ? location.mapName : location.name
        cell.textField?.stringValue = value
        cell.toolTip = "\(location.name) · \(location.mapName)"
        return cell
    }

    func tableViewSelectionDidChange(_ notification: Notification) {
        guard (notification.object as? NSTableView) === catalogTable else { return }
        updateCatalogSelection()
    }

    private func updateCatalogSelection() {
        let canBrowse = catalogAvailableForClient && !state.closing
        catalogSearch.isEnabled = canBrowse
        catalogCategory.isEnabled = canBrowse
        catalogMap.isEnabled = canBrowse
        catalogTable.isEnabled = canBrowse
        if !catalogAvailableForClient {
            catalogTitle.stringValue = "Свои координаты"
            catalogDescription.stringValue = "Для \(catalogClientFamily == "midnight" ? "Midnight" : "Forever") готовых точек пока нет. Используй XYZ или сохранённые точки."
            catalogRoute.stringValue = ""
            catalogRoute.isHidden = true
            catalogHint.stringValue = ""
            catalogFillButton.isEnabled = false
            return
        }
        guard let location = selectedCatalogLocation else {
            catalogTitle.stringValue = "Место не выбрано"
            catalogDescription.stringValue = "Измени поиск или фильтр, чтобы найти нужное место."
            catalogRoute.stringValue = ""
            catalogRoute.isHidden = true
            catalogHint.stringValue = "Выбери место из списка."
            catalogFillButton.isEnabled = false
            return
        }
        catalogTitle.stringValue = location.name
        catalogDescription.stringValue = "\(location.mapName) · карта \(location.mapID)\n\(location.description)"
        let route = (location.route ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        catalogRoute.stringValue = route.isEmpty ? "" : route + "\nДо точки — телепорт; между картами — портал или транспорт."
        catalogRoute.isHidden = route.isEmpty
        let position = catalogPosition
        let sameMap = position?.mapID == location.mapID
        catalogFillButton.isEnabled = canReadPosition && position != nil && sameMap && location.unavailableNote == nil
        if let reason = location.unavailableNote {
            catalogHint.stringValue = reason
        } else if position == nil {
            catalogHint.stringValue = "Сначала считай позицию на нужной карте."
        } else if !sameMap {
            let destination: String
            switch location.mapID {
            case 0: destination = "Восточных королевств"
            case 1: destination = "Калимдора"
            case 530: destination = "Запределья"
            case 571: destination = "Нордскола"
            default: destination = "карты «\(location.mapName)»"
            }
            catalogHint.stringValue = "Сначала доберись до \(destination): переход между картами выполняет портал или транспорт."
        } else {
            catalogHint.stringValue = appliedCatalogID == location.id
                ? "Координаты подставлены. Переход — по кнопке «Телепорт по XYZ»."
                : "Подставь координаты в X, Y и Z. Переход — по кнопке «Телепорт по XYZ»."
        }
    }

    private func renderProcesses(_ updated: [GameProcess]) {
        let selected = choices.indices.contains(processes.indexOfSelectedItem) ? choices[processes.indexOfSelectedItem].pid : nil
        choices = updated
        processes.removeAllItems()
        if updated.isEmpty {
            processes.addItem(withTitle: "WoW не запущен")
        } else {
            processes.addItems(withTitles: updated.map(\.title))
            let preferred = updated.firstIndex(where: { $0.pid == selected })
                ?? updated.firstIndex(where: { $0.supported }) ?? 0
            processes.selectItem(at: preferred)
        }
        configureCatalogFilters()
    }

    private func render(_ snapshot: EngineSnapshot) {
        let previous = state
        state = snapshot
        let clientChanged = previous.buildNumber != snapshot.buildNumber
        if clientChanged || previous.positionGeneration != snapshot.positionGeneration || (previous.attached && !snapshot.attached) {
            currentPosition = nil
            appliedCatalogID = nil
            savedPoints = [HWPosition?](repeating: nil, count: 3)
            for field in [teleportX, teleportY, teleportZ] { field.stringValue = "" }
            if clientChanged {
                configureCatalogFilters()
                catalogSearch.stringValue = ""
                catalogCategory.selectItem(at: 0)
                catalogMap.selectItem(at: 0)
                applyCatalogFilters()
            } else if catalogMap.indexOfSelectedItem == 1 { applyCatalogFilters() }
        }
        buildBadge.stringValue = snapshot.attached && snapshot.buildNumber > 0
            ? "\(snapshot.buildNumber == 68974 ? "MIDNIGHT" : "FOREVER") \(snapshot.buildNumber) · ПРОТОТИП"
            : "FOREVER / MIDNIGHT · ПРОТОТИП"
        let canChoose = !snapshot.attached && !snapshot.busy
        processes.isEnabled = canChoose && !choices.isEmpty
        refreshButton.isEnabled = canChoose
        connectButton.title = snapshot.attached ? "Отключить" : "Подключить"
        connectButton.isEnabled = !snapshot.busy && (snapshot.attached || !choices.isEmpty)
        let needsDiscovery = snapshot.attached && !snapshot.ready && !snapshot.pendingRestore && !snapshot.active && !snapshot.climbActive && !snapshot.flyActive
        let needsCalibration = needsDiscovery && snapshot.calibrationStage > 0
        connectButton.keyEquivalent = !snapshot.attached && !needsCalibration ? "\r" : ""
        calibrateButton.keyEquivalent = needsCalibration ? "\r" : ""
        retryButton.isHidden = !needsDiscovery || needsCalibration
        retryButton.isEnabled = needsDiscovery && !snapshot.busy
        calibrationCard.isHidden = !needsCalibration
        speedCard.isHidden = needsCalibration
        if previous.calibrationStage != snapshot.calibrationStage {
            coordinateX.stringValue = ""
            coordinateY.stringValue = ""
        }
        calibrationTitle.stringValue = "Определение персонажа · шаг \(snapshot.calibrationStage == 2 ? 2 : 1) из 2"
        calibrationInstruction.stringValue = snapshot.calibrationStage == 2
            ? "Пройди несколько шагов, остановись и снова выполни команду. Введи новые X и Y."
            : "Стоя на месте, введи команду в чат игры и перенеси X и Y в поля ниже."
        coordinateX.isEnabled = needsCalibration && !snapshot.busy
        coordinateY.isEnabled = needsCalibration && !snapshot.busy
        updateCalibrationButton()
        speedSwitch.isEnabled = (snapshot.ready || snapshot.active || snapshot.speedPendingRestore) && !snapshot.busy
        speedSwitch.state = snapshot.active || snapshot.speedPendingRestore ? .on : .off
        slider.isEnabled = snapshot.ready && !snapshot.speedPendingRestore && !snapshot.busy
        presets.isEnabled = snapshot.ready && !snapshot.speedPendingRestore && !snapshot.busy
        multiplierInput.isEnabled = snapshot.ready && !snapshot.speedPendingRestore && (!snapshot.busy || isEditingMultiplier)
        speedCard.alphaValue = snapshot.ready || snapshot.active || snapshot.speedPendingRestore ? 1 : 0.58
        climbSwitch.isEnabled = (snapshot.climbReady || snapshot.climbActive || snapshot.climbPendingRestore) && !snapshot.busy
        climbSwitch.state = snapshot.climbActive || snapshot.climbPendingRestore ? .on : .off
        climbCard.alphaValue = snapshot.climbReady || snapshot.climbActive || snapshot.climbPendingRestore ? 1 : 0.58
        if snapshot.climbPendingRestore {
            climbLabel.stringValue = "Возврат не подтверждён. Выключи подъём, чтобы повторить."
            climbLabel.textColor = .systemOrange
        } else if snapshot.climbActive {
            climbLabel.stringValue = "Экспериментальный режим включён. Повышает высоту шага. Проверь на крутом склоне."
            climbLabel.textColor = .secondaryLabelColor
        } else if snapshot.climbReady {
            climbLabel.stringValue = "Экспериментальный режим. Повышает высоту шага. Проверь на крутом склоне."
            climbLabel.textColor = .secondaryLabelColor
        } else {
            climbLabel.stringValue = snapshot.attached
                ? "Режим недоступен для этого состояния персонажа."
                : "Подключись к персонажу, чтобы включить подъём."
            climbLabel.textColor = .secondaryLabelColor
        }
        flySwitch.isEnabled = (snapshot.flyReady || snapshot.flyActive || snapshot.flyPendingRestore) && !snapshot.busy
        flySwitch.state = snapshot.flyActive || snapshot.flyPendingRestore ? .on : .off
        flyCard.alphaValue = snapshot.flyReady || snapshot.flyActive || snapshot.flyPendingRestore || snapshot.flyWithdrawn ? 1 : 0.58
        if snapshot.flyPendingRestore {
            flyLabel.stringValue = "Ожидаю выхода из полёта. Приземлись и повтори выключение."
            flyLabel.textColor = .systemOrange
        } else if snapshot.flyActive {
            flyLabel.stringValue = snapshot.flyAirborne
                ? "В воздухе. Приземлись перед выключением."
                : "Полёт разрешён. Нажми прыжок для взлёта."
            flyLabel.textColor = .secondaryLabelColor
        } else if snapshot.flyWithdrawn {
            flyLabel.stringValue = "Игра сняла разрешение после взлёта. Полёт остановлен; можно повторить попытку на земле."
            flyLabel.textColor = .systemOrange
        } else if snapshot.flyReady {
            flyLabel.stringValue = "Пробный режим. Включи и нажми прыжок для взлёта. Выключай после приземления."
            flyLabel.textColor = .secondaryLabelColor
        } else {
            flyLabel.stringValue = snapshot.attached
                ? "Режим недоступен для этого состояния персонажа."
                : "Подключись к персонажу, чтобы включить полёт."
            flyLabel.textColor = .secondaryLabelColor
        }
        let activeCount = [snapshot.active, snapshot.climbActive, snapshot.flyActive].filter { $0 }.count
        let anyActive = activeCount > 0
        let anyReady = snapshot.ready || snapshot.climbReady || snapshot.flyReady
        stateLabel.stringValue = snapshot.pendingRestore ? "НУЖНО ВЫКЛЮЧИТЬ"
            : activeCount > 1 ? "ЭФФЕКТЫ ВКЛЮЧЕНЫ"
            : snapshot.active ? "СКОРОСТЬ ВКЛЮЧЕНА" : snapshot.climbActive ? "ПОДЪЁМ ВКЛЮЧЁН"
            : snapshot.flyActive ? (snapshot.flyAirborne ? "В ВОЗДУХЕ" : "ПОЛЁТ РАЗРЕШЁН")
            : anyReady ? "ПОДКЛЮЧЕНО" : needsCalibration ? "КАЛИБРОВКА" : snapshot.attached ? (snapshot.busy ? "ПОИСК" : "НУЖЕН ПОИСК") : "НЕ ПОДКЛЮЧЕНО"
        let discoveryNeedsAttention = needsDiscovery && !snapshot.busy
        stateLabel.textColor = snapshot.pendingRestore || discoveryNeedsAttention ? .systemOrange : anyActive ? accent : anyReady ? .systemGreen : .secondaryLabelColor
        statusLabel.stringValue = snapshot.message
        statusLabel.textColor = snapshot.failed || discoveryNeedsAttention ? .systemOrange : .secondaryLabelColor
        if snapshot.busy { progress.startAnimation(nil) } else { progress.stopAnimation(nil) }
        if snapshot.active && !snapshot.busy && (!previous.active || previous.busy) && !isEditingMultiplier {
            selectedMultiplier = snapshot.multiplier
        }
        updateMultiplierDisplay()
        updateTeleportControls()
    }

    private func number(_ value: Float) -> String {
        String(format: "%.2f", Double(value)).replacingOccurrences(of: ".", with: ",")
    }

    private func positionNumber(_ value: Float) -> String {
        String(format: "%.3f", Double(value)).replacingOccurrences(of: ".", with: ",")
    }

    private var canReadPosition: Bool {
        state.attached && state.ready && !state.busy && !state.closing && !state.pendingRestore
    }

    private var canTeleport: Bool {
        canReadPosition && state.teleportReady && state.positionGeneration != 0
    }

    private func manualDestination() -> HWPosition? {
        guard var target = currentPosition, target.generation != 0,
              target.generation == state.positionGeneration,
              let x = coordinateValue(teleportX.stringValue),
              let y = coordinateValue(teleportY.stringValue),
              let z = coordinateValue(teleportZ.stringValue),
              [x, y, z].allSatisfy({ abs($0) <= Float(TeleportLocation.coordinateLimit) }) else { return nil }
        target.x = x
        target.y = y
        target.z = z
        return target
    }

    private func acceptPosition(_ position: HWPosition, fillDestination: Bool) -> Bool {
        guard !state.closing, position.generation != 0, position.generation == state.positionGeneration,
              position.x.isFinite, position.y.isFinite, position.z.isFinite else { return false }
        currentPosition = position
        if fillDestination {
            appliedCatalogID = nil
            teleportX.stringValue = positionNumber(position.x)
            teleportY.stringValue = positionNumber(position.y)
            teleportZ.stringValue = positionNumber(position.z)
        }
        if catalogMap.indexOfSelectedItem == 1 { applyCatalogFilters() }
        updateTeleportControls()
        return true
    }

    private func updateTeleportControls() {
        readPositionButton.isEnabled = canReadPosition
        teleportDisclosure.isEnabled = !state.closing
        for field in [teleportX, teleportY, teleportZ] {
            field.isEnabled = canTeleport && currentPosition?.generation == state.positionGeneration
        }
        teleportButton.isEnabled = canTeleport && manualDestination() != nil
        updateCatalogSelection()
        teleportCard.alphaValue = state.attached ? 1 : 0.58
        if let position = currentPosition, position.generation == state.positionGeneration {
            currentPositionLabel.stringValue = "Считано: X \(number(position.x)) · Y \(number(position.y)) · Z \(number(position.z))"
        } else {
            currentPositionLabel.stringValue = "X — · Y — · Z —"
        }
        if !state.attached {
            teleportStatus.stringValue = "Подключись к персонажу, чтобы считать позицию."
        } else if state.closing {
            teleportStatus.stringValue = "Приложение завершает подключение."
        } else if state.pendingRestore {
            teleportStatus.stringValue = "Сначала выключи режимы, ожидающие возврата."
        } else if currentPosition == nil {
            teleportStatus.stringValue = "Сначала нажми «Считать позицию». Сохранённые точки работают в пределах текущей карты."
        } else if state.teleportReady && state.positionGeneration != 0 {
            teleportStatus.stringValue = "В пределах текущей карты. Остановись и отпусти клавиши движения. После перехода начни двигаться, чтобы обновить положение."
        } else {
            teleportStatus.stringValue = "Остановись и отпусти клавиши движения: нужна неподвижность на земле или в обычном полёте. После смены карты считай позицию заново."
        }
        teleportStatus.textColor = state.pendingRestore ? .systemOrange : .secondaryLabelColor
        for index in savedPoints.indices {
            let position = savedPoints[index]
            let matchesScope = position?.generation == state.positionGeneration && state.positionGeneration != 0
            savePointButtons[index].isEnabled = canReadPosition && state.positionGeneration != 0
            goPointButtons[index].isEnabled = canTeleport && matchesScope
            if let position, matchesScope {
                savedPointLabels[index].stringValue = "Точка \(index + 1) · X \(number(position.x))\nY \(number(position.y)) · Z \(number(position.z))"
            } else {
                savedPointLabels[index].stringValue = "Точка \(index + 1) · пусто"
            }
        }
    }

    private func updateMultiplierDisplay() {
        multiplierLabel.stringValue = "\(number(selectedMultiplier))×"
        slider.floatValue = selectedMultiplier
        presets.selectedSegment = Self.multiplierValues.firstIndex(where: { abs($0 - selectedMultiplier) < 0.001 }) ?? -1
        if !isEditingMultiplier { multiplierInput.stringValue = number(selectedMultiplier) }
        updateMultiplierInputValidation()
        if state.speedPendingRestore {
            speedLabel.stringValue = "Возврат скоростей не подтверждён. Выключи ускорение, чтобы повторить."
        } else if state.ready {
            let appliedMultiplier = state.active && state.multiplier > 0 ? state.multiplier : 1
            let baseRun = state.speed / appliedMultiplier
            let baseFlight = state.flightSpeed / appliedMultiplier
            let run = state.active ? state.speed : baseRun * selectedMultiplier
            let flight = state.active ? state.flightSpeed : baseFlight * selectedMultiplier
            let preview = state.active ? "" : " при включении"
            speedLabel.stringValue = "Бег: \(number(run)) · Полёт: \(number(flight)) ед./с\(preview)\nОбычно — бег: \(number(baseRun)) · полёт: \(number(baseFlight))"
        } else if state.active {
            speedLabel.stringValue = "Возврат скоростей не подтверждён. Выключи ускорение, чтобы повторить."
        } else if state.attached {
            speedLabel.stringValue = state.calibrationStage > 0
                ? "Сначала определи своего персонажа по координатам выше."
                : "Поле скорости ещё не определено. Можно повторить поиск."
        } else {
            speedLabel.stringValue = "Подключись к персонажу, чтобы включить скорость."
        }
    }

    @objc private func selectionChanged() {
        guard !state.attached, !state.busy else { return }
        configureCatalogFilters()
        applyCatalogFilters()
        statusLabel.stringValue = "Выбери WoW и нажми «Подключить»."
    }

    @objc private func refresh() { bridge.refresh() }

    @objc private func connectOrDisconnect() {
        delayedMultiplier?.cancel()
        if state.attached { bridge.disconnect(); return }
        guard choices.indices.contains(processes.indexOfSelectedItem) else { return }
        bridge.connect(choices[processes.indexOfSelectedItem].pid)
    }

    @objc private func retrySearch() {
        delayedMultiplier?.cancel()
        bridge.retryDiscovery()
    }

    private func coordinateValue(_ text: String) -> Float? {
        let normalized = text.trimmingCharacters(in: .whitespacesAndNewlines)
            .replacingOccurrences(of: ",", with: ".")
            .replacingOccurrences(of: "−", with: "-")
        guard let value = Float(normalized), value.isFinite else { return nil }
        return value
    }

    private func updateCalibrationButton() {
        calibrateButton.isEnabled = state.attached && state.calibrationStage > 0
            && !state.ready && !state.active && !state.climbActive && !state.flyActive && !state.pendingRestore && !state.busy
            && coordinateValue(coordinateX.stringValue) != nil && coordinateValue(coordinateY.stringValue) != nil
    }

    private func multiplierValue(_ text: String) -> Float? {
        guard let value = coordinateValue(text),
              value >= Float(HW_SPEED_MIN_MULTIPLIER), value <= Float(HW_SPEED_MAX_MULTIPLIER) else { return nil }
        return (value * 100).rounded() / 100
    }

    private func updateMultiplierInputValidation() {
        let valid = !isEditingMultiplier || multiplierValue(multiplierInput.stringValue) != nil
        multiplierInput.textColor = valid ? .labelColor : .systemOrange
        multiplierHint.stringValue = valid
            ? "От \(Int(HW_SPEED_MIN_MULTIPLIER)) до \(Int(HW_SPEED_MAX_MULTIPLIER))×"
            : "Введи число от \(Int(HW_SPEED_MIN_MULTIPLIER)) до \(Int(HW_SPEED_MAX_MULTIPLIER))"
        multiplierHint.textColor = valid ? .secondaryLabelColor : .systemOrange
        speedSwitch.isEnabled = (state.active || state.speedPendingRestore || (state.ready && valid)) && !state.busy
    }

    func controlTextDidBeginEditing(_ notification: Notification) {
        if (notification.object as? NSTextField) === multiplierInput { isEditingMultiplier = true }
    }

    func controlTextDidChange(_ notification: Notification) {
        if (notification.object as? NSTextField) === catalogSearch {
            applyCatalogFilters()
            return
        }
        if let field = notification.object as? NSTextField,
           [teleportX, teleportY, teleportZ].contains(where: { $0 === field }) {
            appliedCatalogID = nil
            updateTeleportControls()
            return
        }
        if (notification.object as? NSTextField) === multiplierInput {
            delayedMultiplier?.cancel()
            guard let value = multiplierValue(multiplierInput.stringValue) else {
                updateMultiplierInputValidation()
                return
            }
            selectedMultiplier = value
            updateMultiplierDisplay()
            scheduleMultiplierUpdate()
            return
        }
        updateCalibrationButton()
    }

    func controlTextDidEndEditing(_ notification: Notification) {
        guard (notification.object as? NSTextField) === multiplierInput else { return }
        let value = multiplierValue(multiplierInput.stringValue)
        isEditingMultiplier = false
        if let value { selectedMultiplier = value }
        updateMultiplierDisplay()
        if value != nil { scheduleMultiplierUpdate() }
    }

    @objc private func checkCoordinates() {
        delayedMultiplier?.cancel()
        guard let x = coordinateValue(coordinateX.stringValue), let y = coordinateValue(coordinateY.stringValue) else { return }
        bridge.calibratePosition(x: x, y: y)
    }

    @objc private func toggleSpeed() {
        delayedMultiplier?.cancel()
        bridge.setEnabled(speedSwitch.state == .on, multiplier: selectedMultiplier)
    }

    @objc private func toggleClimb() {
        delayedMultiplier?.cancel()
        bridge.setClimbEnabled(climbSwitch.state == .on)
    }

    @objc private func toggleFly() {
        delayedMultiplier?.cancel()
        bridge.setFlyEnabled(flySwitch.state == .on)
    }

    @objc private func toggleTeleportDetails() {
        teleportDetails.isHidden.toggle()
        teleportDisclosure.title = teleportDetails.isHidden
            ? "Точка назначения и сохранённые точки" : "Скрыть точки и координаты"
        teleportDisclosure.image = NSImage(systemSymbolName: teleportDetails.isHidden ? "chevron.right" : "chevron.down", accessibilityDescription: nil)
    }

    @objc private func teleportFieldsEdited() {
        updateTeleportControls()
    }

    @objc private func fillCatalogLocation() {
        guard canReadPosition, let position = catalogPosition, let location = selectedCatalogLocation,
              position.mapID == location.mapID, location.unavailableNote == nil else { return }
        func coordinate(_ value: Double) -> String {
            let text = String(value)
            return (text.hasSuffix(".0") ? String(text.dropLast(2)) : text).replacingOccurrences(of: ".", with: ",")
        }
        teleportX.stringValue = coordinate(location.x)
        teleportY.stringValue = coordinate(location.y)
        teleportZ.stringValue = coordinate(location.z)
        appliedCatalogID = location.id
        updateTeleportControls()
    }

    @objc private func readCurrentPosition() {
        guard canReadPosition else { return }
        bridge.readPosition { [weak self] position in
            guard let self, let position else { return }
            _ = self.acceptPosition(position, fillDestination: true)
        }
    }

    @objc private func teleportToCoordinates() {
        guard canTeleport, let target = manualDestination() else { return }
        delayedMultiplier?.cancel()
        bridge.teleport(to: target)
    }

    @objc private func saveSessionPoint(_ sender: NSButton) {
        let index = sender.tag
        guard canReadPosition, state.positionGeneration != 0, savedPoints.indices.contains(index) else { return }
        bridge.readPosition { [weak self] position in
            guard let self, let position, self.acceptPosition(position, fillDestination: false) else { return }
            self.savedPoints[index] = position
            self.updateTeleportControls()
        }
    }

    @objc private func goToSessionPoint(_ sender: NSButton) {
        let index = sender.tag
        guard canTeleport, savedPoints.indices.contains(index), let target = savedPoints[index],
              target.generation == state.positionGeneration else { return }
        delayedMultiplier?.cancel()
        bridge.teleport(to: target)
    }

    @objc private func sliderChanged() {
        selectedMultiplier = (slider.floatValue * 20).rounded() / 20
        updateMultiplierDisplay()
        scheduleMultiplierUpdate()
    }

    @objc private func presetChanged() {
        guard Self.multiplierValues.indices.contains(presets.selectedSegment) else { return }
        selectedMultiplier = Self.multiplierValues[presets.selectedSegment]
        updateMultiplierDisplay()
        scheduleMultiplierUpdate()
    }

    private func scheduleMultiplierUpdate() {
        delayedMultiplier?.cancel()
        guard state.active, !state.speedPendingRestore else { return }
        let value = selectedMultiplier
        let work = DispatchWorkItem { [weak self] in self?.bridge.updateMultiplier(value) }
        delayedMultiplier = work
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.18, execute: work)
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        delayedMultiplier?.cancel()
        NSApp.terminate(nil)
        return false
    }
}

private final class AppDelegate: NSObject, NSApplicationDelegate {
    private let bridge = EngineBridge()
    private var mainWindow: SpeedWindowController?
    private var terminationPending = false

    func applicationDidFinishLaunching(_ notification: Notification) {
        NSApp.setActivationPolicy(.regular)
        installMenu()
        mainWindow = SpeedWindowController(bridge: bridge)
        mainWindow?.showWindow(nil)
        NSApp.activate(ignoringOtherApps: true)
        bridge.refresh()
    }

    private func installMenu() {
        let menu = NSMenu()
        let appItem = NSMenuItem()
        menu.addItem(appItem)
        let appMenu = NSMenu()
        appMenu.addItem(withTitle: "О H-WoW Local", action: #selector(NSApplication.orderFrontStandardAboutPanel(_:)), keyEquivalent: "")
        appMenu.addItem(.separator())
        appMenu.addItem(withTitle: "Завершить H-WoW Local", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        appItem.submenu = appMenu
        NSApp.mainMenu = menu
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard !terminationPending else { return .terminateLater }
        terminationPending = true
        bridge.endSession { [weak self] restored, flyPending in
            if restored {
                sender.reply(toApplicationShouldTerminate: true)
                return
            }
            let alert = NSAlert()
            alert.messageText = "Возврат настроек движения не подтверждён"
            alert.informativeText = flyPending
                ? "Останься в приложении. Приземлись и повтори выключение полёта."
                : "Не удалось подтвердить возврат скорости, подъёма по склонам или полёта. Можно остаться в приложении и повторить выключение нужного режима."
            alert.addButton(withTitle: "Остаться")
            alert.addButton(withTitle: "Закрыть приложение")
            if alert.runModal() == .alertFirstButtonReturn {
                self?.terminationPending = false
                self?.bridge.remainOpen()
                sender.reply(toApplicationShouldTerminate: false)
            } else {
                sender.reply(toApplicationShouldTerminate: true)
            }
        }
        return .terminateLater
    }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        mainWindow?.showWindow(nil)
        return true
    }
}

let application = NSApplication.shared
private let applicationDelegate = AppDelegate()
application.delegate = applicationDelegate
application.run()
