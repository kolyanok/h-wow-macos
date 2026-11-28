import Foundation
import Dispatch

private let uiCompletionMessage: UInt32 = 0x8001
private var currentWindowsApplication: WindowsApplication?

private func T(_ russian: String, _ english: String) -> String {
    AppLanguage.current.usesEnglish ? english : russian
}
private func wide<Result>(_ value: String, _ body: (UnsafePointer<UInt16>) -> Result) -> Result {
#if HWOW_LEGACY_UTF16
    // Diagnostic-only before/after fixture. Never enabled in the shipped app.
    Array(value.utf16).withUnsafeBufferPointer { buffer in
        var terminated = Array(buffer)
        terminated.append(0)
        return terminated.withUnsafeBufferPointer { body($0.baseAddress!) }
    }
#else
    // Win32 consumes the buffer synchronously. Swift provides the terminator
    // and keeps the transcoded storage alive for the complete call. Avoid the
    // UTF16View -> Array exact-count specialization that trapped on a dynamic
    // engine status string in the Windows preview.
    value.withCString(encodedAs: UTF16.self, body)
#endif
}
private func number(_ value: Float, digits: Int = 2) -> String {
    String(format: "%.*f", locale: AppLanguage.current.numberLocale, digits, Double(value))
}
private func cName(_ process: HWProcess) -> String {
    var copy = process
    return withUnsafePointer(to: &copy.name) {
        $0.withMemoryRebound(to: CChar.self, capacity: 128) { String(cString: $0) }
    }
}

private enum ID {
    static let title = 10, subtitle = 11, languageLabel = 12, language = 13
    static let clientLabel = 20, client = 21, refresh = 22, connect = 23, cancel = 24, badge = 25
    static let speedTitle = 30, speed = 31, multiplier = 32, speeds = 33, slider = 34
    static let presetBase = 40, customLabel = 50, custom = 51, apply = 52, speedHelp = 53
    static let climb = 60, climbHint = 61, fly = 62, flyHint = 63
    static let positionTitle = 70, readPosition = 71, position = 72
    static let xLabel = 73, x = 74, yLabel = 75, y = 76, zLabel = 77, z = 78, teleport = 79
    static let savedLabelBase = 90, saveBase = 100, goBase = 110
    static let catalogTitle = 120, search = 121, category = 122, map = 123, locations = 124
    static let locationDescription = 125, fill = 126, count = 127, status = 130
    static let divider = 140
}

private struct EngineSnapshot {
    var attached = false, ready = false, active = false, pendingRestore = false
    var speedReady = false, flyReady = false, flyActive = false, teleportReady = false
    var pid: Int32 = 0, build: Int32 = 0
    var generation: UInt64 = 0
    var multiplier: Float = 2, run: Float = 0, flight: Float = 0
    var message = ""

    init() {}
    init(_ engine: OpaquePointer) {
        attached = hw_engine_is_attached(engine) != 0
        ready = hw_engine_is_ready(engine) != 0
        speedReady = hw_engine_is_speed_ready(engine) != 0
        active = hw_engine_is_active(engine) != 0
        pendingRestore = hw_engine_has_pending_restore(engine) != 0
        flyReady = hw_engine_is_fly_ready(engine) != 0
        flyActive = hw_engine_is_fly_active(engine) != 0
        teleportReady = hw_engine_is_teleport_ready(engine) != 0
        pid = hw_engine_pid(engine)
        build = hw_engine_build(engine)
        generation = hw_engine_position_generation(engine)
        multiplier = hw_engine_multiplier(engine)
        run = hw_engine_current_speed(engine)
        flight = hw_engine_current_flight_speed(engine)
        if let message = hw_engine_message(engine) { self.message = String(cString: message) }
    }
}

private struct TeleportCatalog: Decodable { let locations: [TeleportLocation] }
private struct TeleportLocation: Decodable {
    let id: String, name: String, category: String, mapID: UInt32, mapName: String
    let x: Double, y: Double, z: Double, description: String
    let aliases: [String]?
    let clientFamilies: [String]?
    let nameEn: String?, categoryEn: String?, mapNameEn: String?, descriptionEn: String?
    let route: String?, routeEn: String?, unavailableReason: String?, unavailableReasonEn: String?

    var displayName: String { AppLanguage.current.usesEnglish ? nameEn ?? name : name }
    var displayCategory: String { AppLanguage.current.usesEnglish ? categoryEn ?? category : category }
    var displayMap: String { AppLanguage.current.usesEnglish ? mapNameEn ?? mapName : mapName }
    var displayDescription: String { AppLanguage.current.usesEnglish ? descriptionEn ?? description : description }
    var displayRoute: String? { AppLanguage.current.usesEnglish ? routeEn ?? route : route }
    var disabledReason: String? {
        AppLanguage.current.usesEnglish ? unavailableReasonEn ?? unavailableReason : unavailableReason
    }
    var isAvailable: Bool { unavailableReason == nil && unavailableReasonEn == nil }
    func matches(_ query: String) -> Bool {
        let values = [name, nameEn ?? "", mapName, mapNameEn ?? "", category,
                      categoryEn ?? "", description, descriptionEn ?? ""] + (aliases ?? [])
        return values.contains { $0.folding(options: [.caseInsensitive, .diacriticInsensitive],
                                            locale: Locale(identifier: "en_US_POSIX")).contains(query) }
    }
}

private final class WindowsApplication {
    private(set) var window: UInt = 0
    private var controls: [Int: UInt] = [:]
    private var controlsCreated = true
    private var fonts: [UInt] = []
    private let worker = DispatchQueue(label: "local.hwow.windows.engine")
    private let completionLock = NSLock()
    private var completions: [() -> Void] = []
    private var engine: OpaquePointer?
    private var snapshot = EngineSnapshot()
    private var busy = false, tickPending = false, closing = false, closed = false, updating = false
    private var notice: String?
    private var processes: [HWProcess] = []
    private var selectedPID: Int32?
    private var multiplier: Float = 2
    private var lastPosition: HWPosition?
    private var saved: [HWPosition?] = [nil, nil, nil]
    private var catalog: [TeleportLocation] = []
    private var visibleLocations: [TeleportLocation] = []
    private var selectedLocationID: String?
    private var categoryKeys: [String?] = [nil]
    private var mapKeys: [UInt32?] = [nil]
    private var categorySelection: String?
    private var mapSelection: UInt32?
    private let presets: [Float] = [1.25, 1.5, 2, 3, 5, 10]
    private let smokeTest = CommandLine.arguments.contains("--smoke-test")
        || CommandLine.arguments.contains("--smoke-ui-states")
    private let smokeUIStates = CommandLine.arguments.contains("--smoke-ui-states")
    private var smokeTicks = 0
    private(set) var smokeExitStatus: Int32 = 0

    init() {
        engine = worker.sync {
            guard let result = hw_engine_create() else { return nil }
            hw_engine_set_language(result, AppLanguage.current.usesEnglish ? 1 : 0)
            return result
        }
        if let engine { snapshot = worker.sync { EngineSnapshot(engine) } }
        loadCatalog()
    }

    func open() -> Bool {
        window = wide("H-WoW Local · Windows") { hw_ui_make_window($0, 1120, 850) }
        guard window != 0 else { return false }
        buildControls()
        guard controlsCreated else { hw_ui_destroy(window); return false }
        guard !smokeTest || !catalog.isEmpty else { hw_ui_destroy(window); return false }
        localize()
        layout()
        if !smokeUIStates { refreshProcesses() }
        hw_ui_timer(window)
        hw_ui_show(window)
        return true
    }

    private func loadCatalog() {
        let executable = URL(fileURLWithPath: CommandLine.arguments.first ?? ".").standardizedFileURL
        let directory = executable.deletingLastPathComponent()
        let candidates = [directory.appendingPathComponent("resources/TeleportLocations.json"),
                          directory.appendingPathComponent("TeleportLocations.json")]
        for path in candidates {
            if let data = try? Data(contentsOf: path),
               let decoded = try? JSONDecoder().decode(TeleportCatalog.self, from: data) {
                catalog = decoded.locations
                return
            }
        }
        notice = T("Не удалось загрузить каталог точек рядом с приложением.",
                   "Could not load the destination catalog next to the app.")
    }

    private func make(_ id: Int, kind: Int32 = 0, font: UInt) {
        let handle = wide("") { hw_ui_control(window, Int32(id), kind, $0) }
        if handle == 0 { controlsCreated = false }
        controls[id] = handle
        hw_ui_set_font(handle, font)
    }

    private func buildControls() {
        let regular = hw_ui_font(window, 10, 0), heading = hw_ui_font(window, 14, 1)
        let title = hw_ui_font(window, 25, 1), large = hw_ui_font(window, 35, 0)
        fonts = [regular, heading, title, large]
        for id in [ID.subtitle, ID.languageLabel, ID.clientLabel, ID.badge, ID.speeds,
                   ID.customLabel, ID.speedHelp, ID.climbHint, ID.flyHint, ID.position,
                   ID.xLabel, ID.yLabel, ID.zLabel, ID.locationDescription, ID.count, ID.status] {
            make(id, font: regular)
        }
        make(ID.title, font: title)
        for id in [ID.speedTitle, ID.positionTitle, ID.catalogTitle] { make(id, font: heading) }
        make(ID.multiplier, font: large)
        for id in [ID.language, ID.client, ID.category, ID.map] { make(id, kind: 4, font: regular) }
        for id in [ID.refresh, ID.connect, ID.cancel, ID.apply, ID.readPosition,
                   ID.teleport, ID.fill] { make(id, kind: 1, font: regular) }
        for id in [ID.speed, ID.climb, ID.fly] { make(id, kind: 2, font: regular) }
        for id in [ID.custom, ID.x, ID.y, ID.z, ID.search] { make(id, kind: 3, font: regular) }
        make(ID.slider, kind: 6, font: regular)
        hw_ui_slider_range(control(ID.slider), 100, 1000)
        hw_ui_slider_position(control(ID.slider), 200)
        make(ID.locations, kind: 5, font: regular)
        for index in presets.indices { make(ID.presetBase + index, kind: 1, font: regular) }
        for index in saved.indices {
            make(ID.savedLabelBase + index, font: regular)
            make(ID.saveBase + index, kind: 1, font: regular)
            make(ID.goBase + index, kind: 1, font: regular)
        }
        make(ID.divider, kind: 7, font: regular)
        set(ID.custom, number(multiplier))
    }

    private func control(_ id: Int) -> UInt { controls[id] ?? 0 }
    private func set(_ id: Int, _ value: String) { wide(value) { hw_ui_text(control(id), $0) } }
    private func text(_ id: Int) -> String {
        var buffer = [UInt16](repeating: 0, count: 4096)
        let count = hw_ui_get_text(control(id), &buffer, Int32(buffer.count))
        return String(decoding: buffer.prefix(max(0, Int(count))), as: UTF16.self)
    }
    private func enable(_ id: Int, _ enabled: Bool) { hw_ui_enable(control(id), enabled ? 1 : 0) }
    private func move(_ id: Int, _ x: Int, _ y: Int, _ width: Int, _ height: Int) {
        hw_ui_move(control(id), Int32(x), Int32(y), Int32(max(1, width)), Int32(max(1, height)))
    }
    private func combo(_ id: Int, _ values: [String], selected: Int) {
        hw_ui_combo_reset(control(id))
        for value in values { wide(value) { hw_ui_combo_add(control(id), $0) } }
        hw_ui_combo_select(control(id), Int32(selected))
    }

    private func localize() {
        updating = true
        defer { updating = false }
        set(ID.title, "H-WoW Local")
        set(ID.subtitle, T("Движение под твоим контролем · Windows x64", "Movement under your control · Windows x64"))
        set(ID.languageLabel, T("Язык", "Language"))
        combo(ID.language, ["English", "Русский"], selected: AppLanguage.current == .en ? 0 : 1)
        set(ID.clientLabel, L("Клиент игры"))
        set(ID.refresh, T("Обновить", "Refresh"))
        set(ID.cancel, T("Отмена", "Cancel"))
        set(ID.speedTitle, L("Скорость бега и полёта"))
        set(ID.speed, T("Включить", "Enable"))
        for (index, value) in presets.enumerated() {
            let formatted = localizedCoordinate(Double(value))
            set(ID.presetBase + index, formatted + "×")
        }
        set(ID.customLabel, L("Свой множитель"))
        set(ID.apply, T("Применить", "Apply"))
        set(ID.speedHelp, L("Бег и полёт вперёд. После смены множителя отпусти клавиши движения и начни двигаться снова."))
        set(ID.climb, T("Подъём по склонам · недоступен", "Slope climbing · unavailable"))
        set(ID.climbHint, T("Эта функция пока не работает.", "This feature currently does not work."))
        set(ID.fly, L("Полёт · пробный"))
        set(ID.flyHint, T("Требует отдельной проверки профиля Windows.", "Requires a separately verified Windows profile."))
        set(ID.positionTitle, T("Позиция и телепорт", "Position and teleport"))
        set(ID.readPosition, L("Считать позицию"))
        set(ID.xLabel, "X"); set(ID.yLabel, "Y"); set(ID.zLabel, "Z")
        set(ID.teleport, L("Телепорт по XYZ"))
        set(ID.catalogTitle, T("Каталог телепортов", "Teleport catalog"))
        set(ID.fill, L("Подставить"))
        for index in saved.indices {
            set(ID.saveBase + index, T("Сохранить", "Save"))
            set(ID.goBase + index, T("Перейти", "Go"))
        }
        repopulateProcesses()
        configureFilters()
        render()
    }

    private func layout() {
        guard window != 0, !controls.isEmpty else { return }
        let width = Int(hw_ui_client_width(window)), height = Int(hw_ui_client_height(window))
        let left = 24, leftWidth = 420, right = 476, rightWidth = max(400, width - right - 24)
        move(ID.title, left, 16, 660, 48)
        move(ID.subtitle, left + 2, 68, 750, 28)
        move(ID.languageLabel, width - 204, 24, 68, 24)
        move(ID.language, width - 136, 20, 112, 150)
        move(ID.clientLabel, left, 112, 380, 24)
        move(ID.badge, width - 430, 112, 406, 24)
        move(ID.client, left, 140, width - 336, 220)
        move(ID.refresh, width - 300, 139, 86, 30)
        move(ID.connect, width - 204, 139, 90, 30)
        move(ID.cancel, width - 104, 139, 80, 30)
        move(ID.divider, left, 182, width - 48, 2)
        move(ID.speedTitle, left, 202, leftWidth - 106, 30)
        move(ID.speed, left + leftWidth - 100, 204, 100, 26)
        move(ID.multiplier, left + 8, 240, 310, 62)
        move(ID.speeds, left + 8, 310, leftWidth - 8, 24)
        move(ID.slider, left, 340, leftWidth, 32)
        for index in presets.indices { move(ID.presetBase + index, left + index * 70, 382, 64, 30) }
        move(ID.customLabel, left, 428, 158, 24)
        move(ID.custom, left + 160, 424, 98, 29)
        move(ID.apply, left + 270, 424, 146, 30)
        move(ID.speedHelp, left, 466, leftWidth, 48)
        move(ID.climb, left, 524, leftWidth, 24)
        move(ID.climbHint, left + 22, 552, leftWidth - 22, 24)
        move(ID.fly, left, 588, leftWidth, 24)
        move(ID.flyHint, left + 22, 616, leftWidth - 22, 38)
        move(ID.positionTitle, right, 202, rightWidth - 156, 30)
        move(ID.readPosition, right + rightWidth - 150, 202, 150, 30)
        move(ID.position, right, 242, rightWidth, 26)
        let fieldWidth = max(80, (rightWidth - 72) / 3)
        for (index, pair) in [(ID.xLabel, ID.x), (ID.yLabel, ID.y), (ID.zLabel, ID.z)].enumerated() {
            let x = right + index * (fieldWidth + 24)
            move(pair.0, x, 284, 18, 24)
            move(pair.1, x + 20, 278, fieldWidth, 30)
        }
        move(ID.teleport, right, 322, rightWidth, 32)
        for index in saved.indices {
            let y = 370 + index * 34
            move(ID.savedLabelBase + index, right, y + 4, rightWidth - 190, 26)
            move(ID.saveBase + index, right + rightWidth - 180, y, 90, 28)
            move(ID.goBase + index, right + rightWidth - 82, y, 82, 28)
        }
        move(ID.catalogTitle, right, 490, rightWidth, 28)
        move(ID.search, right, 528, rightWidth, 28)
        move(ID.category, right, 568, (rightWidth - 12) / 2, 230)
        move(ID.map, right + (rightWidth + 12) / 2, 568, (rightWidth - 12) / 2, 230)
        let listHeight = max(85, height - 568 - 230)
        move(ID.locations, right, 608, rightWidth, listHeight)
        move(ID.count, right, 612 + listHeight, rightWidth - 126, 24)
        move(ID.fill, right + rightWidth - 120, 612 + listHeight, 120, 28)
        move(ID.locationDescription, left, 674, leftWidth, max(70, height - 764))
        move(ID.status, left, height - 72, width - 48, 60)
    }

    private func postUI(_ completion: @escaping () -> Void) {
        completionLock.lock()
        completions.append(completion)
        completionLock.unlock()
        hw_ui_post(window, uiCompletionMessage)
    }

    private func deliverCompletions() {
        completionLock.lock()
        let pending = completions
        completions.removeAll()
        completionLock.unlock()
        for completion in pending { completion() }
    }

    /// Render the post-connect refusal path without opening any game process.
    /// Use dynamic C-string round trips, matching engine status ingestion, then
    /// verify the text actually stored by the native Win32 status control.
    private func exerciseSmokeUIState(unicode: Bool, readOnlyReady: Bool = false) {
        let baseline = readOnlyReady ? T(
            "Профиль чтения подтверждён. Координаты персонажа доступны; изменение скорости, полёт и телепорт ещё не подтверждены и отключены.",
            "The read-only profile is verified. Character coordinates are available; speed changes, flight and teleport are not yet verified and remain disabled.") : T(
            "Файл клиента распознан, но Windows-профиль памяти ещё не подтверждён. Чтение персонажа и функции движения недоступны.",
            "Client file recognized, but its Windows memory layout is not verified yet. Character reads and movement controls are unavailable.")
        let source = baseline + (unicode ? " · Кириллица / Unicode 🐉𐐷👩🏽‍💻" : "")
        let dynamic = source.withCString { String(cString: $0) }
        var state = EngineSnapshot()
        state.attached = true
        state.ready = readOnlyReady
        state.speedReady = false
        state.flyReady = false
        state.teleportReady = false
        state.pid = 54046 // Synthetic UI data only: no attach or process API call.
        state.build = 68974
        state.message = dynamic
        notice = nil
        accept(state)
        configureFilters()
        let disabled = [ID.speed, ID.slider, ID.custom, ID.apply, ID.fly, ID.teleport, ID.fill,
                        ID.x, ID.y, ID.z, ID.climb, ID.language, ID.client]
            + presets.indices.map { ID.presetBase + $0 }
        let controlsSafe = disabled.allSatisfy { hw_ui_enabled(control($0)) == 0 }
            && hw_ui_enabled(control(ID.connect)) != 0
            && (hw_ui_enabled(control(ID.readPosition)) != 0) == readOnlyReady
        let textMatches = text(ID.status) == dynamic
        if !controlsSafe || !textMatches { smokeExitStatus = 2 }
        let result = controlsSafe && textMatches ? "passed" : "FAILED"
        let label = readOnlyReady ? "read-only profile Unicode status"
            : unicode ? "connected Unicode status" : "connected discovery-refused status"
        ("UI regression " + label + " [" + AppLanguage.current.rawValue + "]: " + result)
            .withCString { hw_ui_smoke_note($0) }
    }

    /// Positive UI-only capability check. The real engine remains unattached;
    /// this never clicks a control or calls a movement operation.
    private func exerciseExperimentalUIState() {
        var state = EngineSnapshot()
        state.attached = true
        state.ready = true
        state.speedReady = true
        state.teleportReady = true
        state.pid = 54046
        state.build = 68974
        state.generation = 7
        state.message = T("Проверка интерфейса экспериментальных функций без подключения к игре.",
                          "Testing experimental UI capabilities without connecting to a game.")
        notice = nil
        accept(state)
        configureFilters()
        let speedControls = [ID.speed, ID.slider, ID.custom, ID.apply, ID.readPosition]
            + presets.indices.map { ID.presetBase + $0 }
        let speedsEnabled = speedControls.allSatisfy { hw_ui_enabled(control($0)) != 0 }
        let teleportBeforeRead = hw_ui_enabled(control(ID.teleport)) == 0
            && hw_ui_enabled(control(ID.fill)) == 0

        let destination = visibleLocations.first(where: { $0.isAvailable })
        var position = HWPosition()
        position.x = 1; position.y = 2; position.z = 3
        position.mapID = destination?.mapID ?? 1
        position.generation = state.generation
        lastPosition = position
        saved[0] = position
        selectedLocationID = destination?.id
        render()
        let teleportAfterRead = [ID.teleport, ID.x, ID.y, ID.z, ID.goBase]
            .allSatisfy { hw_ui_enabled(control($0)) != 0 }
            && hw_ui_enabled(control(ID.fill)) != 0
        let unsupportedDisabled = hw_ui_enabled(control(ID.fly)) == 0
            && hw_ui_enabled(control(ID.climb)) == 0

        state.generation += 1
        accept(state)
        let oldTokenRejected = hw_ui_enabled(control(ID.teleport)) == 0
            && hw_ui_enabled(control(ID.goBase)) == 0
            && hw_ui_enabled(control(ID.fill)) == 0
        let passed = speedsEnabled && teleportBeforeRead && teleportAfterRead
            && unsupportedDisabled && oldTokenRejected
        if !passed { smokeExitStatus = 2 }
        ("UI regression experimental capability and position-token gates ["
            + AppLanguage.current.rawValue + "]: " + (passed ? "passed" : "FAILED"))
            .withCString { hw_ui_smoke_note($0) }
    }

    private func accept(_ value: EngineSnapshot) {
        let changedContext = value.pid != snapshot.pid || value.build != snapshot.build
            || !value.attached
            || (lastPosition != nil && value.generation != lastPosition!.generation)
        snapshot = value
        if changedContext {
            lastPosition = nil
            saved = [nil, nil, nil]
        }
        render()
    }

    private func perform(_ action: @escaping (OpaquePointer) -> HWPosition?,
                         completion: ((HWPosition?) -> Void)? = nil) {
        guard !busy, !tickPending, !closing, let engine else { return }
        // Reset before exposing the queued operation to Cancel/Close. Resetting
        // inside the worker would erase a cancellation issued while it waits.
        hw_engine_reset_cancel(engine)
        busy = true
        notice = nil
        render()
        worker.async { [weak self] in
            guard let self else { return }
            let result = action(engine)
            let state = EngineSnapshot(engine)
            self.postUI { [weak self] in
                guard let self else { return }
                self.busy = false
                self.accept(state)
                if state.active {
                    self.multiplier = state.multiplier
                    self.set(ID.custom, number(state.multiplier))
                    hw_ui_slider_position(self.control(ID.slider), Int32((state.multiplier * 100).rounded()))
                }
                completion?(result)
                self.render()
                if self.closing { self.beginShutdown() }
            }
        }
    }

    private func tick() {
        guard !busy, !tickPending, !closing, !closed, let engine else { return }
        tickPending = true
        worker.async { [weak self] in
            guard let self else { return }
            _ = hw_engine_tick(engine)
            let state = EngineSnapshot(engine)
            self.postUI { [weak self] in
                guard let self else { return }
                self.tickPending = false
                self.accept(state)
                if self.closing { self.beginShutdown() }
            }
        }
    }

    private func refreshProcesses() {
        guard !busy, !closing, !snapshot.attached else { return }
        busy = true
        render()
        worker.async { [weak self] in
            guard let self else { return }
            var result = [HWProcess](repeating: HWProcess(), count: 128)
            let count = result.withUnsafeMutableBufferPointer {
                hw_list_processes($0.baseAddress, Int32($0.count))
            }
            result = Array(result.prefix(max(0, min(Int(count), result.count))))
            self.postUI { [weak self] in
                guard let self else { return }
                self.processes = result
                if let pid = self.selectedPID, !result.contains(where: { $0.pid == pid }) {
                    self.selectedPID = nil
                }
                self.busy = false
                self.repopulateProcesses()
                self.render()
                if self.closing { self.beginShutdown() }
            }
        }
    }

    private func repopulateProcesses() {
        let placeholder = processes.isEmpty
            ? T("WoW не запущен", "WoW is not running")
            : L("Выбери запущенный WoW.")
        let values = [placeholder] + processes.map {
            cName($0) + " · " + String($0.pid)
                + ($0.supported != 0 ? "" : T(" · неподдерживаемый", " · unsupported"))
        }
        let index = selectedPID.flatMap { pid in processes.firstIndex(where: { $0.pid == pid }) }.map { $0 + 1 } ?? 0
        combo(ID.client, values, selected: index)
    }

    private var positionIsCurrent: Bool {
        guard let position = lastPosition else { return false }
        return snapshot.attached && snapshot.ready && snapshot.generation == position.generation
    }

    private var teleportAllowed: Bool {
        positionIsCurrent && snapshot.teleportReady && !snapshot.pendingRestore
    }

    private func render() {
        guard window != 0, !controls.isEmpty else { return }
        let idle = !busy && !tickPending && !closing
        let writing = idle && snapshot.ready && snapshot.attached && !snapshot.pendingRestore
        let speedWriting = writing && snapshot.speedReady
        let selectedProcess = selectedPID.flatMap { pid in processes.first(where: { $0.pid == pid }) }
        set(ID.connect, snapshot.attached ? T("Отключить", "Disconnect") : L("Подключить"))
        set(ID.refresh, snapshot.attached ? T("Найти", "Find player") : T("Обновить", "Refresh"))
        set(ID.badge, snapshot.attached
            ? (snapshot.active ? T("СКОРОСТЬ ВКЛЮЧЕНА", "SPEED ENABLED") : T("ПОДКЛЮЧЕНО", "CONNECTED"))
                + " · " + String(snapshot.build)
            : T("WINDOWS x64 · НЕ ПОДКЛЮЧЕНО", "WINDOWS x64 · DISCONNECTED"))
        enable(ID.language, idle && !snapshot.attached)
        enable(ID.client, idle && !snapshot.attached && !processes.isEmpty)
        enable(ID.refresh, idle && (!snapshot.attached
            || !snapshot.active && !snapshot.flyActive && !snapshot.pendingRestore))
        enable(ID.connect, idle && (snapshot.attached || (selectedProcess.map { $0.supported != 0 } ?? false)))
        enable(ID.cancel, busy && !closing)
        enable(ID.speed, speedWriting)
        hw_ui_check(control(ID.speed), snapshot.active ? 1 : 0)
        enable(ID.slider, speedWriting)
        enable(ID.custom, speedWriting)
        enable(ID.apply, speedWriting)
        for index in presets.indices { enable(ID.presetBase + index, speedWriting) }
        enable(ID.climb, false)
        hw_ui_check(control(ID.climb), 0)
        enable(ID.fly, writing && snapshot.flyReady)
        hw_ui_check(control(ID.fly), snapshot.flyActive ? 1 : 0)
        set(ID.multiplier, number(multiplier) + "×")
        set(ID.speeds, snapshot.ready
            ? T("Бег: ", "Run: ") + number(snapshot.run) + " · " + T("Полёт: ", "Flight: ") + number(snapshot.flight)
            : T("Подключись к персонажу, чтобы включить скорость.", "Connect to your character to enable speed."))
        enable(ID.readPosition, writing)
        if let p = lastPosition, positionIsCurrent {
            set(ID.position, "X " + number(p.x) + " · Y " + number(p.y) + " · Z " + number(p.z)
                + " · " + T("карта ", "map ") + String(p.mapID))
        } else { set(ID.position, T("Сначала считай текущую позицию.", "Read the current position first.")) }
        for id in [ID.x, ID.y, ID.z, ID.teleport] { enable(id, writing && teleportAllowed) }
        for index in saved.indices {
            let p = saved[index]
            set(ID.savedLabelBase + index, p.map {
                String(index + 1) + " · " + number($0.x, digits: 1) + ", "
                    + number($0.y, digits: 1) + ", " + number($0.z, digits: 1)
            } ?? (String(index + 1) + " · " + T("пусто", "empty")))
            enable(ID.saveBase + index, writing && positionIsCurrent)
            enable(ID.goBase + index, writing && teleportAllowed
                && p?.generation == snapshot.generation && p?.mapID == lastPosition?.mapID)
        }
        let selected = selectedLocation
        enable(ID.fill, idle && teleportAllowed && selected?.isAvailable == true
            && selected?.mapID == lastPosition?.mapID)
        let status = closing ? T("Возвращаю исходные настройки перед закрытием…", "Restoring movement settings before closing…")
            : busy ? T("Выполняется операция… ", "Working… ") + snapshot.message
            : notice ?? snapshot.message
        set(ID.status, status.isEmpty ? L("Запусти WoW и нажми обновить.") : status)
        renderLocationDescription()
    }

    private var selectedLocation: TeleportLocation? {
        selectedLocationID.flatMap { id in visibleLocations.first(where: { $0.id == id }) }
    }

    private func familyLocations() -> [TeleportLocation] {
        guard snapshot.build != 0 else { return catalog }
        let family = snapshot.build == 68974 ? "midnight" : "forever"
        return catalog.filter { $0.clientFamilies?.contains(family) ?? true }
    }

    private func configureFilters() {
        let locations = familyLocations()
        let categories = Array(Set(locations.map(\.category))).sorted()
        categoryKeys = [nil] + categories.map { Optional($0) }
        if let selected = categorySelection, !categories.contains(selected) { categorySelection = nil }
        combo(ID.category, [T("Все категории", "All categories")] + categories.map { category in
            locations.first(where: { $0.category == category })?.displayCategory ?? category
        }, selected: categoryKeys.firstIndex(where: { $0 == categorySelection }) ?? 0)
        let maps = Array(Set(locations.map(\.mapID))).sorted()
        mapKeys = [nil] + maps.map { Optional($0) }
        if let selected = mapSelection, !maps.contains(selected) { mapSelection = nil }
        combo(ID.map, [T("Все карты", "All maps")] + maps.map { id in
            (locations.first(where: { $0.mapID == id })?.displayMap ?? String(id)) + " · " + String(id)
        }, selected: mapKeys.firstIndex(where: { $0 == mapSelection }) ?? 0)
        filterLocations()
    }

    private func filterLocations() {
        let query = text(ID.search).trimmingCharacters(in: .whitespacesAndNewlines)
            .folding(options: [.caseInsensitive, .diacriticInsensitive], locale: Locale(identifier: "en_US_POSIX"))
        visibleLocations = familyLocations().filter {
            (categorySelection == nil || $0.category == categorySelection)
                && (mapSelection == nil || $0.mapID == mapSelection)
                && (query.isEmpty || $0.matches(query))
        }
        hw_ui_list_reset(control(ID.locations))
        for location in visibleLocations {
            wide(location.displayName + " — " + location.displayMap
                 + (location.isAvailable ? "" : T(" [недоступно]", " [unavailable]"))) {
                hw_ui_list_add(control(ID.locations), $0)
            }
        }
        if !visibleLocations.contains(where: { $0.id == selectedLocationID }) {
            selectedLocationID = visibleLocations.first?.id
        }
        let selection = selectedLocationID.flatMap { id in visibleLocations.firstIndex(where: { $0.id == id }) } ?? -1
        hw_ui_list_select(control(ID.locations), Int32(selection))
        set(ID.count, String(visibleLocations.count) + " / " + String(catalog.count)
            + T(" точек · поиск RU / EN", " locations · search RU / EN"))
        render()
    }

    private func renderLocationDescription() {
        guard let location = selectedLocation else {
            set(ID.locationDescription, catalog.isEmpty
                ? T("Каталог не загружен.", "Catalog is not loaded.")
                : T("Нет подходящих мест.", "No matching destinations."))
            return
        }
        var value = location.displayName + "\n" + location.displayMap + " · "
            + T("карта ", "map ") + String(location.mapID) + "\n" + location.displayDescription
        if let reason = location.disabledReason { value += "\n" + reason }
        else if let route = location.displayRoute { value += "\n" + route }
        if let position = lastPosition, position.mapID != location.mapID {
            value += "\n" + T("Нужна другая карта: используй обычный портал или транспорт.",
                             "Different map: use a normal portal or transport first.")
        }
        set(ID.locationDescription, value)
    }

    private func connectOrDisconnect() {
        if snapshot.attached {
            perform({ engine in _ = hw_engine_detach(engine); return nil })
        } else if let pid = selectedPID {
            perform({ engine in
                if hw_engine_attach(engine, pid) != 0 {
                    _ = hw_engine_discover(engine, nil, nil)
                }
                return nil
            }, completion: { [weak self] _ in self?.configureFilters() })
        }
    }

    private func setMultiplier(_ value: Float, applyActive: Bool = true) {
        guard snapshot.speedReady else { render(); return }
        guard value.isFinite, value >= 1, value <= 10 else {
            notice = T("Множитель должен быть числом от 1 до 10.", "The multiplier must be a number from 1 to 10.")
            render(); return
        }
        multiplier = value
        set(ID.custom, number(value))
        hw_ui_slider_position(control(ID.slider), Int32((value * 100).rounded()))
        render()
        if applyActive && snapshot.active {
            perform({ engine in _ = hw_engine_set_speed(engine, value); return nil })
        }
    }

    private func customMultiplier() {
        guard let value = Float(text(ID.custom).replacingOccurrences(of: ",", with: ".")) else {
            notice = T("Введи числовой множитель от 1 до 10.", "Enter a numeric multiplier from 1 to 10.")
            render(); return
        }
        setMultiplier(value)
    }

    private func readPosition(save index: Int? = nil) {
        perform({ engine in
            var position = HWPosition()
            return hw_engine_read_position(engine, &position) != 0 ? position : nil
        }, completion: { [weak self] position in
            guard let self, let position, self.snapshot.attached, self.snapshot.ready,
                  position.generation == self.snapshot.generation else { return }
            self.lastPosition = position
            if let index { self.saved[index] = position }
            self.render()
        })
    }

    private func teleport(to position: HWPosition) {
        guard teleportAllowed, position.generation == snapshot.generation,
              position.mapID == lastPosition?.mapID else { return }
        perform({ engine in
            var target = position
            _ = hw_engine_teleport(engine, &target)
            return nil
        })
    }

    private func teleportCoordinates() {
        guard var target = lastPosition, teleportAllowed else { return }
        let values = [ID.x, ID.y, ID.z].map {
            Float(text($0).trimmingCharacters(in: .whitespacesAndNewlines).replacingOccurrences(of: ",", with: "."))
        }
        guard values.allSatisfy({ $0?.isFinite == true }) else {
            notice = T("Введи корректные числовые X, Y и Z.", "Enter valid numeric X, Y and Z coordinates.")
            render(); return
        }
        target.x = values[0]!; target.y = values[1]!; target.z = values[2]!
        teleport(to: target)
    }

    private func changeLanguage() {
        guard !snapshot.attached, !busy, !tickPending, !closing else { return }
        let language: AppLanguage = hw_ui_combo_index(control(ID.language)) == 1 ? .ru : .en
        AppLanguage.select(language)
        notice = nil
        localize()
        set(ID.custom, number(multiplier))
        if let engine {
            worker.async { [weak self] in
                hw_engine_set_language(engine, language.usesEnglish ? 1 : 0)
                let state = EngineSnapshot(engine)
                self?.postUI { [weak self] in self?.accept(state) }
            }
        }
    }

    private func requestClose() {
        guard !closing, !closed else { return }
        closing = true
        if let engine { hw_engine_cancel(engine) } // The API explicitly permits cancellation from the UI thread.
        render()
        beginShutdown()
    }

    private func beginShutdown() {
        guard closing, !busy, !tickPending, !closed else { return }
        guard let engine else {
            closed = true
            hw_ui_destroy(window)
            return
        }
        busy = true
        worker.async { [weak self] in
            guard let self else { return }
            _ = hw_engine_detach(engine)
            let state = EngineSnapshot(engine)
            let finished = !state.attached && !state.pendingRestore
            if finished { hw_engine_destroy(engine) }
            self.postUI { [weak self] in
                guard let self else { return }
                self.busy = false
                if finished {
                    self.engine = nil
                    self.closed = true
                    hw_ui_stop_timer(self.window)
                    hw_ui_destroy(self.window)
                } else {
                    self.closing = false
                    self.accept(state)
                    self.notice = T("Восстановление ещё не завершено. Приземлись в игре и повтори отключение или закрытие.",
                                    "Restoration is still pending. Land in game, then retry disconnecting or closing.")
                    self.render()
                }
            }
        }
    }

    func handle(_ nativeWindow: UInt, _ message: UInt32, _ wp: UInt, _ lp: Int) -> Int {
        switch message {
        case uiCompletionMessage: deliverCompletions(); return 0
        case 0x0005: layout(); return 0 // WM_SIZE
        case 0x0024: hw_ui_minimum_size(nativeWindow, lp, 1080, 875); return 0 // WM_GETMINMAXINFO
        case 0x0113:
            smokeTicks += 1
            if smokeUIStates {
                if smokeTicks == 2 { exerciseSmokeUIState(unicode: false) }
                if smokeTicks == 4 { exerciseSmokeUIState(unicode: true) }
                if smokeTicks == 6 { exerciseSmokeUIState(unicode: true, readOnlyReady: true) }
                if smokeTicks == 8 { exerciseExperimentalUIState() }
                if smokeTicks >= 10 && !busy && !tickPending { requestClose() }
                return 0
            }
            if smokeTest && smokeTicks >= 8 && !busy && !tickPending { requestClose() }
            else { tick() }
            return 0 // WM_TIMER
        case 0x0010: requestClose(); return 0 // WM_CLOSE
        case 0x0002:
            closed = true
            hw_ui_stop_timer(window)
            hw_ui_quit()
            return 0
        case 0x0133, 0x0134, 0x0135, 0x0138:
            let id = Int(hw_ui_control_id(lp))
            let accent = [ID.title, ID.multiplier, ID.badge].contains(id)
            return hw_ui_control_colour(wp, lp, accent ? 1 : 0)
        case 0x0114: // WM_HSCROLL: only apply after the drag is released.
            if UInt(bitPattern: lp) == control(ID.slider) {
                let value = Float(hw_ui_slider_value(control(ID.slider))) / 100
                let code = Int(wp & 0xffff)
                setMultiplier(value, applyActive: code != 5)
            }
            return 0
        case 0x0111:
            guard !updating, !closing else { return 0 }
            let id = Int(wp & 0xffff), notification = Int((wp >> 16) & 0xffff)
            if id == ID.search && notification == 0x0300 { filterLocations(); return 0 }
            if notification == 1 {
                switch id {
                case ID.language: changeLanguage()
                case ID.client:
                    let index = Int(hw_ui_combo_index(control(ID.client))) - 1
                    selectedPID = processes.indices.contains(index) ? processes[index].pid : nil
                    render()
                case ID.category:
                    let index = Int(hw_ui_combo_index(control(ID.category)))
                    categorySelection = categoryKeys.indices.contains(index) ? categoryKeys[index] : nil
                    filterLocations()
                case ID.map:
                    let index = Int(hw_ui_combo_index(control(ID.map)))
                    mapSelection = mapKeys.indices.contains(index) ? mapKeys[index] : nil
                    filterLocations()
                case ID.locations:
                    let index = Int(hw_ui_list_index(control(ID.locations)))
                    selectedLocationID = visibleLocations.indices.contains(index) ? visibleLocations[index].id : nil
                    render()
                default: break
                }
                return 0
            }
            guard notification == 0 else { return 0 }
            if id == ID.cancel {
                if let engine { hw_engine_cancel(engine) }
                notice = T("Отменяю операцию…", "Cancelling the operation…")
                render(); return 0
            }
            guard !busy, !tickPending else { return 0 }
            switch id {
            case ID.refresh:
                if snapshot.attached {
                    perform({ engine in _ = hw_engine_discover(engine, nil, nil); return nil })
                } else { refreshProcesses() }
            case ID.connect: connectOrDisconnect()
            case ID.speed:
                guard snapshot.speedReady else { render(); return 0 }
                let enable = hw_ui_checked(control(ID.speed)) != 0
                let value = multiplier
                perform({ engine in
                    if enable { _ = hw_engine_set_speed(engine, value) }
                    else { _ = hw_engine_disable(engine) }
                    return nil
                })
            case ID.fly:
                let enable = hw_ui_checked(control(ID.fly))
                perform({ engine in _ = hw_engine_set_fly(engine, enable); return nil })
            case ID.apply: customMultiplier()
            case ID.readPosition: readPosition()
            case ID.teleport: teleportCoordinates()
            case ID.fill:
                if let location = selectedLocation, location.isAvailable,
                   teleportAllowed, location.mapID == lastPosition?.mapID {
                    set(ID.x, localizedCoordinate(location.x))
                    set(ID.y, localizedCoordinate(location.y))
                    set(ID.z, localizedCoordinate(location.z))
                }
            default:
                if presets.indices.contains(id - ID.presetBase) {
                    setMultiplier(presets[id - ID.presetBase])
                } else if saved.indices.contains(id - ID.saveBase) {
                    readPosition(save: id - ID.saveBase)
                } else if saved.indices.contains(id - ID.goBase), let position = saved[id - ID.goBase] {
                    teleport(to: position)
                }
            }
            return 0
        default: return hw_ui_default(nativeWindow, message, wp, lp)
        }
    }

    func releaseFonts() {
        for font in fonts { hw_ui_delete_font(font) }
        fonts.removeAll()
    }
}

@_cdecl("hwow_swift_window_proc")
public func dispatchHWoWWindowsMessage(_ window: UInt, _ message: UInt32,
                                      _ wparam: UInt, _ lparam: Int) -> Int {
    guard let application = currentWindowsApplication else {
        return hw_ui_default(window, message, wparam, lparam)
    }
    return application.handle(window, message, wparam, lparam)
}

@main
private enum HWoWWindowsMain {
    static func main() {
        if let flag = CommandLine.arguments.firstIndex(of: "--language"),
           CommandLine.arguments.indices.contains(flag + 1),
           let language = AppLanguage(rawValue: CommandLine.arguments[flag + 1]) {
            AppLanguage.select(language)
        }
        let application = WindowsApplication()
        currentWindowsApplication = application
        guard application.open() else { hw_ui_exit(1); return }
        let result = hw_ui_loop(application.window)
        application.releaseFonts()
        currentWindowsApplication = nil
        if application.smokeExitStatus != 0 { hw_ui_exit(application.smokeExitStatus) }
        if result != 0 { hw_ui_exit(result) }
    }
}

