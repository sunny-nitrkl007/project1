# AisJhm2DataServer — Architecture Analysis

> **Scope:** As-built analysis of the `aisJhm2DataServer` AIS task and its `AisJhm2RequestProcessor` library, as of the current workspace state.
> **Method:** Static analysis of source, build scripts, runtime configuration and linked binaries. Nothing was executed on target.
> **Evidence tags used throughout:**
> - **[V]** Verified directly in code, config, or binary metadata (with file/line reference).
> - **[I]** Inferred from code structure or naming, but not proven end-to-end.
> - **[A]** Assumption about deployment or runtime that the workspace cannot confirm.

---

## 0. Source Inventory and Traceability

| Area | Path (relative to this doc) | Notes |
|---|---|---|
| Task executable | [aisJhm2DataServer.cpp](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/aisJhm2DataServer.cpp), [aisJhm2DataServer.h](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/aisJhm2DataServer.h) | 183 + 49 LOC |
| Request processor library (`libaisJhm2RequestProc.a`) | [AisJhm2RequestProcessor/](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/) | ≈ 10.5 kLOC. The main `.cpp` is 5,374 LOC |
| Build | [aisJhm2/SConscript](../../prod/infrastructure/aisJhm/aisJhm2/SConscript), [aisJhm2DataServer/SConscript](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/SConscript), [AisJhm2RequestProcessor/SConscript](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/SConscript) | `aisWeb` build is commented out **[V]** |
| Runtime config | [config/AisJhm2DataServer.rb](../../config/AisJhm2DataServer.rb), [config/CommonTasks.rb](../../config/CommonTasks.rb), `config/Robot_*.rb` | |
| API examples | [doc/api/Standalone Payload.postman_collection.json](<../api/Standalone Payload.postman_collection.json>) | HTTP contract examples |
| Legacy static web page | [aisJhm2/aisWeb/](../../prod/infrastructure/aisJhm/aisJhm2/aisWeb/) | Not built: the `buildit('aisWeb')` line is commented out. Its script queries unrelated parameters (`EastingTop`, `NorthingTop`, …) through `jhm2CgiApp.cgi`. It is not the production UI **[V]** |
| Unit tests | — | No test sources exist under `aisJhm/` **[V]** |
| JHM2 framework (linked) | `TES-common-ais/prod/common/jhm2/` (`Jhm2IpcServer`, `Jhm2IpcClient`, `Jhm2RequestProcessor`, `Jhm2RequestBuilder`, `jhm2CgiApp`) | §3.1 explains how the linked variant was confirmed |
| JHM2 message types | `eta-ais/prod/machineCommon/content/prod/common/jhm2/Jhm2Param/` | `Jhm2ParamMsgRequest`, `Jhm2ParamMsg`, `Jhm2SimpleParam`, `Jhm2CmdResponseMsg` |
| AIS task framework | `eta-ais/prod/coretech/ais_task/ais/task/` (`Task.cpp`, `TaskCore.cpp`, `CycleBasedExecutive.cpp`) | |
| SCS request helpers | `CPM-Loader-ais/prod/common/interfaces/{LpsSaJobMgrReqstChannel,LpsSaWeighReqstChannel,LpsSaListMgr,LpsSaTotals,AutonomyConditionDiagnostics}/`, `eta-ais/…/interfaces/CalibrationRequestUI/` | Header-only. Each uses a mutex and a condition variable |

The `build-A7H4-adv/prod/infrastructure/aisJhm` tree is identical to `prod/infrastructure/aisJhm`, ignoring build outputs. `diff -rq` reported no differences **[V]**. Line numbers in this document refer to the `prod/` copy.

---

## 1. Application Overview

### 1.1 Purpose

`aisJhm2DataServer` is a **cycle-based AIS task** that acts as the **backend-for-frontend (BFF)** of the LPS-SA payload web UI (Standalone/Advanced Payload) on CPM wheel-loader controllers. The UI is served to the machine display or a browser. It reaches the task through the HTTP CGI program `jhm2CgiApp.cgi`, which forwards each request over a local Unix-domain socket.

The task does three things:

1. **Aggregation and presentation.** It caches state published by the payload apps (JobMgr, WeighApp, Totals, ListMgr, Autonomy Condition Diagnostics) and by platform sources (DataLink, PartNumbers, ShmClock, EventDiagnosticData). It turns that state into UI-ready JSON/XML. This includes unit conversion, decimal precision, show/hide feature flags, and pop-up bitmasks.
2. **Command routing.** It parses UI command JSON and translates each command into SCS requests for the owning app (JobMgr, WeighApp, Totals, ListMgr, Calibration, Printer, DemoApp, SystemRestart).
3. **Local feature ownership.** It owns several features directly:
   - Display state and settings (units, language, brightness, service mode, verification mode)
   - Frequently-used short lists and target weights
   - Keypad soft-button actions
   - The BEM (Battery-Electric Machine) simulator
   - Internal-MSN (machine serial number) resolution and the resulting system restart
   - A raw CAN payload broadcast to the front dash display
   - Raising and clearing autonomy conditions (`BEMSimDerate`, `BEMSimLevelWarning`)

The class comment in [aisJhm2DataServer.h](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/aisJhm2DataServer.h) describes a "PcmRemoteTask… curses interface". That text is stale and copy-pasted. It does not describe this code **[V]**.

### 1.2 Key Use Cases

| # | Use case | Entry point |
|---|---|---|
| UC1 | UI polls the live payload screen (bucket/truck weight, accuracy, passes, tip-off state, task, truck/material/tags) | `PayloadInfo` → [`processParamRequestPayloadInfo`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L2450) |
| UC2 | UI heartbeat: sends the display document ID (`did`) and gets the SW version plus the show/hide SHA1 | `Heartbeat` → [`processParamRequestHeartbeat`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L2389) |
| UC3 | Operator payload buttons (Store, Reweigh, Zero, Clear, −1, Standby, Tip-off, Manual add) | Legacy chain in [`processCmdRequest(const std::string&)`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L3543) |
| UC4 | Edit lists, truck/material/tag info, target weight, recipes, subtotals | List, `*Info_Wr`, and recipe handlers ([AisJhm2Recipes.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2Recipes.cpp)) |
| UC5 | Totals, reports, tickets, printing, USB export | [AisJhm2Totals.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2Totals.cpp), [AisJhm2Ticket.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2Ticket.cpp), [AisJhm2USBSave.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2USBSave.cpp) |
| UC6 | Service mode: calibration steps, weigh range, sensor IDs, IMU pitch offset, LFT seal/settings | `CAL*_Wr`, `SetWeigh_LowLimit_Wr`, [AisJhm2LFT.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2LFT.cpp), [AisJhm2PayloadServiceDashboard.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2PayloadServiceDashboard.cpp) |
| UC7 | Diagnostics and service dashboards (JSON/XML files produced by ACD or WeighApp) | `FileRequest` handlers, [AisJhm2ServiceHistory.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2ServiceHistory.cpp) |
| UC8 | Keypad soft-buttons on the DataLink (cycle lists/target, zero, reweigh, standby, split, multi-task) | [AisJhm2Keypad.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2Keypad.cpp) |
| UC9 | Machine configuration change: resolve the internal MSN, publish `MachineSN`, request a system restart | [`machineConfigCheck`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L5190) |
| UC10 | Demo mode: force MSN `CAT99999` and drive DemoApp. Auto-exit 30 s after the UI stops polling | `Demo_App_Inputs_Wr` / `Demo_App_Inputs_Rd` |
| UC11 | BEM simulator: estimate battery state of charge from fuel burn and raise derate/warning conditions | [AisJhm2BEMSim.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2BEMSim.cpp), [BEMSim/](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/BEMSim/) |
| UC12 | Front-dash payload digits over raw CAN | [AisJhm2CANProcess.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2CANProcess.cpp) |

### 1.3 Role in the CPM/AIS System

- **Launch.** It runs as an auxiliary process with `autoRestart: true` and `timeBetweenRestarts_s: 2` **[V]** ([CommonTasks.rb](../../config/CommonTasks.rb), key `"AISJhm2DataServer"`).
- **Runtime parameters [V]** ([AisJhm2DataServer.rb](../../config/AisJhm2DataServer.rb)):
  - Scheduling: `cycleRate_hz = 20.0`, `SCHED_RR` priority 1, `loggerThreshold = error`
  - Storage: `storageRoot = /opt/appdata/CPM/AisJhm2DataServer/nvm`, `tempRoot = /tmp/appdata/CPM/AisJhm2DataServer`
  - MSN mapping file: `msnLinkageMappingAU2020Path = /opt/CPM/config/msn_linkage_mapping_au2020.json`
- **`MachineSN` producer.** This task is the SCS producer of `MachineSN`. `ScsToRos2Bridge` forwards it to the ROS2 `MachSerialNumApp` **[V]** ([ScsToRos2Bridge.h](../../apps/ScsToRos2Bridge/ScsToRos2Bridge.h) L168).
- **ROS2 bridge dependency.** JobMgr request/response, `AisJhm2TxChannel`, and `LoadRecord` reach their ROS2-ported owners through `ScsToRos2Bridge` **[V]** (CommonTasks.rb L13–15, ScsToRos2Bridge.h L143–148).
- **Instance naming.** The CommonTasks key is `AISJhm2DataServer`, but the config file and in-code task name are `AisJhm2DataServer`. The launcher's mapping of instance name to config file was not verified here **[A]**.

---

## 2. Component Architecture

### 2.1 Major Components

| Component | Type | Responsibility | Source |
|---|---|---|---|
| `aisJhm2DataServer` | `task::Task` subclass, function-local static singleton | AIS lifecycle. Reads `MachineType`. Owns the IPC server. Sets and clears autonomy conditions | [aisJhm2DataServer.cpp](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/aisJhm2DataServer.cpp) |
| `Jhm2IpcServer` | Framework (TES-common) | Non-blocking `AF_UNIX` stream server on abstract socket `\0jhm2CgiLocalSocket`. One request per connection | `TES-common-ais/prod/common/jhm2/Jhm2Ipc/Jhm2IpcServer.cpp` |
| `Jhm2RequestProcessor` | Framework abstract base | Deserializes `Jhm2ParamMsgRequest` (`TypeRestorer`), calls `getResponse()`, serializes the result, and deletes it | `TES-common-ais/prod/common/jhm2/Jhm2RequestProcessor/` |
| `AisJhm2RequestProcessor` | Concrete processor; large class | Handler maps, all handlers, input aggregation (`update`), persistence and publication (`postUpdate`). ≈116 methods and ≈70 data members across **12 translation units** | [AisJhm2RequestProcessor.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.h) |
| Feature partials | Same class, split by file | Totals, Ticket, LFT, WorkTool, Recipes, ServiceHistory, PayloadServiceDashboard, BEMSim, USBSave, Keypad | `AisJhm2*.cpp` |
| `AisJhm2ScsInputs` / `AisJhm2ScsOutputs` | `SCSInputs`/`SCSOutputs` containers | Rate-monitored SCS inputs (Demo, AisJhm2Tx, EventDiagnosticData, Dispatch). `MachineSN` output | [AisJhm2ScsInputs.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2ScsInputs.h), [AisJhm2ScsOutputs.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2ScsOutputs.h) |
| `AisJhm2DisplayState` | Extends `LpsSaUIDisplayState` | Units, language, brightness, weight precision/interval/capacity, service and verification mode, heartbeat, document ID. Boost binary persistence | [AisJhm2DisplayState.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2DisplayState.h) |
| `ShowHideConfig` | Mutex-guarded `ptree` | UI feature flags from `UI_SHOW_FEATURE_CONFIG_*.json`, with a cached serialization and SHA1 | [ShowHideConfig.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/ShowHideConfig.h) |
| `AisJhm2FrequentList` ×6 | Short-list model | Truck, Material, and Tag1–4 frequently-used lists (top 6). Boost binary persistence | [AisJhm2FrequentList.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2FrequentList.h) |
| `AisJhm2TargetWtSelection` | Short-list model | Frequently-used target weights (top 6) | [AisJhm2TargetWtSelection.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2TargetWtSelection.h) |
| `AisJhm2CANProcess` | Raw SocketCAN writer | Packs display strings into nibbles and writes CAN frames `0x700`/`0x701` on `can0` about every 100 ms | [AisJhm2CANProcess.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2CANProcess.cpp) |
| `BEMSimCnfgMgr` (+ `BEMSimAlgorithm`, `BEMSimCnfgStorage`) | Simulator | State-of-charge model, charge/discharge, derate/warning latch events, config persistence | [BEMSimCnfgMgr.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/BEMSim/BEMSimCnfgMgr.h) |
| `Keypad_t` + `processKeypad*` | Input mapper | Maps DataLink button PIDs `0xD11ECB`–`0xD11ED0` to payload actions | [AisJhm2Keypad.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2Keypad.h) |
| `OperatorIdListMgr` | Reused from `apps/LpsSaListMgrApp` | Operator-ID CSV state | Included by the relative path `../../../../../apps/LpsSaListMgrApp/OperatorIdListMgr.hpp` **[V]** |
| `AisJhm2MultiParam`, `AisJhm2FileMsg`, `AisJhm2{Bool,Uint,Float,FloatArray}Param` | Response DTOs | Grouped JSON/XML params. Raw file pass-through | `AisJhm2MultiParam.h`, `AisJhm2FileMsg.h`, … |
| Variant hook | Link-time strategy | `getApplicationVariant()` returns `ADVANCED` (`adv/`) or `STANDALONE` (`sa/`), selected by `TARGET_APP_VARIANT` | [adv/…_impl.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/adv/AisJhm2RequestProcessor_impl.cpp), [sa/…_impl.cpp](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/sa/AisJhm2RequestProcessor_impl.cpp) |
| `lps_common` | C objects compiled into the library | `LpsCommonWeight.c` (unit conversion and formatting), `LpsCommonLookUpTblUtility.c` | AisJhm2RequestProcessor/SConscript |

### 2.2 Component Diagram

```mermaid
flowchart TB
  subgraph Proc["Process: aisJhm2DataServer (single AIS task)"]
    direction TB
    TASK["aisJhm2DataServer<br/>(task::Task)"]
    IPC["Jhm2IpcServer<br/>AF_UNIX @jhm2CgiLocalSocket"]
    subgraph RP["AisJhm2RequestProcessor (libaisJhm2RequestProc.a)"]
      direction TB
      DISP["Dispatch layer<br/>getResponse / processParam, Cmd, FileRequest<br/>3 x unordered_map of member-fn pointers"]
      LEG["Legacy command chain<br/>(if/else on calib / calibstr)"]
      AGG["update(): input aggregation"]
      POST["postUpdate(): persist + publish"]
      subgraph Feat["Feature partials"]
        TOT["Totals / Ticket / USBSave"]
        LFT["LFT / WorkTool"]
        REC["Recipes"]
        PSD["PayloadServiceDashboard / ServiceHistory"]
        BEMH["BEMSim handlers"]
        KP["Keypad"]
      end
      subgraph Model["Owned state"]
        DS["AisJhm2DisplayState"]
        SH["ShowHideConfig"]
        FL["AisJhm2FrequentList x6"]
        TW["AisJhm2TargetWtSelection"]
        BEM["BEMSimCnfgMgr"]
        MC["MachineConfig, TotalFuel, popup bitsets"]
      end
      subgraph IO["I/O adapters"]
        SCSIN["AisJhm2ScsInputs"]
        SCSOUT["AisJhm2ScsOutputs (MachineSN)"]
        HLP["Request helpers<br/>JobMgr, Weigh, Totals, ListMgr, ACD, CalUI"]
        CH["Raw channels (InterfaceDb)"]
        CAN["AisJhm2CANProcess (can0)"]
      end
    end
  end
  TASK -->|owns| IPC
  TASK -->|owns, drives| RP
  IPC -->|processRequest| DISP
  DISP --> LEG
  DISP --> Feat
  DISP --> Model
  AGG --> Model
  AGG --> SCSIN
  AGG --> HLP
  AGG --> CH
  AGG --> CAN
  POST --> Model
  POST --> CH
  Feat --> HLP
  LEG --> HLP
  LEG --> SCSOUT
  KP --> HLP
```

### 2.3 Internal Dependencies

- **Task → processor.** `aisJhm2DataServer` calls `configure`, `update`, `postUpdate`, and `cleanup` directly. It reads and clears the four **public** BEM event flags **[V]** ([aisJhm2DataServer.cpp L139–161](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/aisJhm2DataServer.cpp#L139)).
- **Process-global strings.** The task writes `MM_Selected_Make_Rd`, `MM_Selected_Machine_Rd`, `MM_Selected_Linkage_Rd`, and `machineMSN`. They are declared `extern` in [machineModelList.h](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/machineModelList.h) and defined in [AisJhm2RequestProcessor.cpp L122–125](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L122). The processor reads them for `MM_Selected_Rd`, demo mode, and `machineConfigCheck` **[V]**.
- **Shared state between features.** Feature files are partial implementations of one class, so every handler can read and write every member **[V]**.
- **Framework entry points bypassed.** The task bypasses the framework's `Jhm2DataServerTaskBase` and `configureProcessor`/`updateProcessor` path. It drives its own `Jhm2IpcServer` instance with the default socket name **[V]**.

---

## 3. Interfaces and Dependencies

### 3.1 Incoming Interface A: JHM2 IPC (from CGI/HTTP)

**Transport [V]** (`TES-common-ais/prod/common/jhm2/Jhm2Ipc/Jhm2IpcServer.cpp`, `Jhm2IpcClient.cpp`):

- **Server socket.** `socket(PF_UNIX, SOCK_STREAM)` with `SO_REUSEADDR`, non-blocking via `FIONBIO`, and an **abstract-namespace** address `"\0jhm2CgiLocalSocket"`. The listen backlog is 10.
- **Server loop.** `update()` calls `select()` with a **zero timeout** once per executive cycle. It accepts all pending connections. For each readable connection it performs **one `read()` of up to 64,000 bytes**, processes the request, performs **one `write()`**, and **closes** the connection.
- **Client.** `Jhm2RequestBuilder` calls `Jhm2IpcClient::requestParams`. It does a blocking `connect`, one `write`, one `read` of up to 64,000 bytes, and `close`. No socket timeout is set.

**Which library variant is linked [V]:**

- DWARF strings in the built `aisJhm2DataServer` binary reference `../../TES-common-ais/prod/common/jhm2/Jhm2Ipc` and `…/Jhm2RequestProcessor`, plus `eta-ais/…/jhm2/Jhm2Param`.
- The workspace-built `libjhm2IpcServer.so` is the single-read TES variant (no "Multi-packet group" string). Only the SDK sysroot copy is multipacket.
- The workspace-built `libjhm2RequestProc.so` has no `configureProcessor`/`m_configured` gating. Only the SDK sysroot copy exports that gating.
- Which `.so` the target loads at runtime depends on deployment and `LD_LIBRARY_PATH` **[A]**.

**Message envelope [V]** (`jhm2CgiApp.cpp`, `Jhm2ParamMsgRequest`):

| CGI query `requestType` | `m_requestType` | Data key routed by `getResponse()` | Response type |
|---|---|---|---|
| `ParameterRequest`, `ParameterRequest2` | `PARAMETER_MSG_REQUEST(_2)` | `paramsRequested` (comma-split set) | `Jhm2ParamMsg` |
| `CommandRequest`, `CommandRequest2` | `COMMAND_MSG_REQUEST(_2)` | `commandRequested` = raw HTTP POST body (JSON) | `Jhm2CmdResponseMsg` |
| `FileRequest` | `FILE_MSG_REQUEST` | `fileRequested` (first element only) | `AisJhm2FileMsg` (raw contents) |
| `ImageRequest`, `ChannelUpdate` | — | No key matches, so `nullptr` | Error. The CGI returns HTTP 500 |

- Every query-string key becomes a `std::set<std::string>` after comma expansion. Because it is a set, **request order is lost and duplicates collapse** **[V]** (`expandString`).
- `outputFormat` defaults to JSON. A `*Request2` request with JSON output is upgraded to `JSON_FORMAT_2` **[V]**.
- [`getResponse`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1887) routes by which **data key** is present, checked in the order params, then command, then file. It does not look at `requestType` **[V]**.
- Example URL **[V]** (Postman collection): `http://<host>:8080/CPM/cgi-bin/jhm2CgiApp.cgi?requestType=ParameterRequest2&paramsRequested=PayloadInfo`

**Handler registry [V]** (built in [`configure`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L231) and the `install*Handlers()` functions):

| Map | Entries | Keys (abridged) |
|---|---|---|
| `paramMsgRequestHandlerMap_` | 40 | `Heartbeat`, `PayloadInfo`, `TargetWeight`, `TargetWeights`, `MaterialInfo`, `TruckInfo`, `PrinterCnfg`, `Units_Rd`/`Language_Rd`/`DisplayBrightness_Rd`/`DisplaySettings`, `ServiceParameters`, `KeyboardLayoutSetting`, `PayloadSettings`, `ServiceMode_Rd`/`ServicePassword_Rd`, `LocalTime`, `CalibrationData`, `OperatorIdCnfg_Rd`, `MachImuPitchOffset`, `CustomListSettings`, `TipoffWeightAdjustData`, `CustomInfo`, `Demo_App_Inputs_Rd`, `UDP_Transfer_Details`, `PayloadLevel2TempInstallCnfg`, `BEMSimCnfg`, `BEMSimInfo`, `USBSaveProgress`, `IMUData`, `TestStatus`, `LifetimeTotals`, `TripATotals`, `TripBTotals`, `AllTotals`, `LFTSummary`, `LFTSealed`, `LFTComponentIds`, `LFTSettings`, `WorkToolInfo` |
| Default param handler ([L2025](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L2025)) | 22 names | `AutoStore_Rd`, `WeighRangeBottom/Size`, `LiftCylinder*_Rd`, `HydOilTempC_Rd`, `Lift/TiltLinkageDC_Rd`, `MM_Selected_Rd`, `LifeTime*_Rd`, `SuggestedCalWeightEntry_Rd`, `SimpleCalList_Rd`, `ActiveEvent_Rd`, `ActiveDiag_Rd`, `ActiveInfo_Rd`, `FaultIdentifier_Rd`, `HornStoreState`. **Unknown names produce no output and no error** |
| `cmdMsgRequestHandlerMap_` | 75 | `TargetWeightEntry`, `*Info_Wr`, list writes, `PrinterCnfg_Wr`, display-setting writes, `PayloadSettings_Wr`, `ServiceMode_Wr`, `ServicePassword_Wr`, `OperatorIdCnfg_Wr`, `SelectTask`, `Tipoff*`, `Custom*_Wr`, `Demo_App_Inputs_Wr`, `UDP_Transfer_Details_Wr`, `BEMSim*_Wr`, `USBSave`, `Weigh{Configuration,Calibration}_Wr`, `TestRun`/`TestRecord`, totals clear/print, `StoredTicket_Prt`, `LFT*_Wr`, `WorkToolInfo_Wr`, recipe and subtotal writes |
| Legacy command chain ([L3600ff](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L3600)) | 27 names | `MM_Selected_MSN_Wr`, `SimpleCal{AdjWeight,Timestamp,ZeroWeight}_Wr`, `CAL{ID,CONTROL,INPUT,COMMAND,STEP}_Wr`, `ReWeighEnable`, `StoreReqstEnable`, `ZeroEnable`, `MinusOneEnable`, `ClearEnable`, `ManualAdd`, `StandBy{Enable,Disable}`, `ManualTipOff{Act,Deact}Reqst`, `Truck/PileTipOffEnable`, `SetWeigh_LowLimit_Wr`, `TipOffTriggerMode_Wr`, `TipOffMode_Wr`, `CalibrationWeightEntry_Wr`, `HornStoreState`, `AutoStore_Wr` |
| `fileMsgRequestHandlerMap_` | 38 | `TruckList`, `MaterialList`, `CustomList1-4`, `DetailedDiagnostics`, `ECMSummary`, `Display/TelematicsServiceDashboard`, `UI_SHOW_FEATURE_CONFIG`, `ServiceHistory`, `Lift/TiltSensorCalibration`, `Weigh{Calibration,Configuration}`, `RecentWeighResults`, `{Material,Truck,Tag1-4}Totals[Today/PreviousDay]`, `TicketHistory`, `TicketDetails`, `PayloadDetails` |

**Interface contracts [V]:**

- **Parameter response.** Each requested name contributes zero or more `Jhm2SimpleParam` or `AisJhm2MultiParam` entries. `processParamRequest` **always returns true**, so partial or empty responses are not errors.
- **Command request.** The body must be a JSON object whose top-level keys are command names.
  - Parse failure returns `{"CommandStatus":"CannotExecute","CommandFailDetails":"Invalid JSON body"}`.
  - An unhandled legacy command returns `…"Unknown Command"`.
  - **The return values of mapped handlers are ignored.** A mapped command is always reported as handled.
- **File response.** The file contents are passed through unchanged.
  - Several handlers return in-band errors with transport success: `{"status":"error"}`, `<Status>Error</Status>`, or `<Status>NotReady</Status>`.
  - `processFileRequestList` and unknown file names return false, which surfaces as HTTP 500 from the CGI.
- **Weights.** Weights on the wire are **display-unit strings** formatted by `lps_common_weight_to_string(value, precision, interval)`. Inbound weights are converted back with `lps_common_weight_to_tonnes`.

### 3.2 Incoming Interface B: AIS/SCS Channels

The task binds these through `task::InterfaceDb::fetch/bind`, the `SCSInputs` container, or the request helpers. Names come from [AisJhm2DataServer.rb](../../config/AisJhm2DataServer.rb) **[V]**.

| Logical name | Data type | Consumed in | Purpose |
|---|---|---|---|
| `LpsSaJobMgrTxChannelInput` (via `jobMgrHelper_`) | `LpsSaJobMgrTxChannelStorage` | `update()` | Truck and remaining weight, pass/store/subtotal counts, tip-off/standby state, simple-cal data, `lftDisabled` |
| `LpsSaJobMgrRespChannelInput` | JobMgr response | helper | Request acknowledgement |
| `LpsSaWeighTxChannelInput` (via `weighAppInf_`) | `LpsSaWeighTxChannelStorage` | `update()` | Bucket weight, `PayloadCalcMeth`, sensor PIDs, pop-up bits, LFT seal |
| `LpsSaWeighRespChannelInput` | WeighApp response | `sendRequestGetResponse` | Paths to service-dashboard and history files |
| `TotalsInput`, `TotalsResponseInput` | `LpsSaTotalsInterface` + response | `update()`, totals handlers | Lifetime and trip totals. Report file paths |
| `ListTxInput`, `ListNotifyInput` | `LpsSaListMgrTxInterface` | `update()`, list handlers | List JSON paths, custom list names, base path |
| `AutonomyConditionDiagnosticsTxChannelInput`, `…ResponseChannelInput` | ACD Tx (SEA list) | `update()` | SEA feature status (Level 1, Level 2, LFT), which drives show/hide |
| `LoadRecordInput` | `LpsSaLoadRecordChannel` | `update()` (≤ 1 per cycle) | Feeds the frequent lists and target weights |
| `PrinterCnfgInput` | `LpsSaTotalsPrinterCnfgInterface` | `update()` | Printer installed flag and config |
| `DisplaySettingsInput` | `LpsSaUIDisplaySettingsInterface` | `update()` | Display settings changed by other apps |
| `ShmClockInput` | `ShmClock` | `update()` | Time zone and UTC offset. Sets the `TZ` environment variable |
| `PartNumbersInput` | `PartNumbers` | `update()` | SW group P/N, and product ID (for MSN resolution) |
| `DataLinkDataInput` | `DataLinkData` (CDL PIDs) | [`processDataLinkInputs`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1148) | Display settings, machine config, fuel, and keypad PIDs (listed below) |
| `DispatchSettingsInput` | `WorkOrderAssistSettingsInterface` | `update()` | Shows or hides Work Order Assist |
| `LpsSaTotalsUSBSaveProgressInput` | USB progress | handler | USB export progress |
| `CalibrationResponseUIInput` | `CalibrationResponseUI` | `calUIClientInf_` | Calibration step feedback |
| SCS `DemoAppTxChannelInput` | `DemoAppTxChannel` | `m_scsInputs` | Demo values |
| SCS `AisJhm2TxChannelInput` | `AisJhm2TxChannel` | `m_scsInputs` | Loop-back of simple-cal data (logged only) |
| SCS `EventDiagnosticDataInput` | `EventDiagnosticData` | [`aisJhmPopUpRead`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1438) | Active CIDs/EIDs mapped to Info/Diag/Event pop-up bits |
| SCS `DispatchTxInput` | `WorkOrderAssistTxInterface` | `m_scsInputs` | Dispatch state |

DataLink PIDs decoded by `processDataLinkInputs` **[V]**:

| PID | Meaning |
|---|---|
| `0xD0022C` | Language |
| `0xF25B` | Units (only from SID `0x28`) |
| `0xD10938` | Weight units |
| `0xD11B8D` | Weight precision |
| `0xD0022B` | Backlight |
| `0xD1000E` | Service mode |
| `0xD10321` | Tool configuration |
| `0xD10049` | Linkage configuration |
| `0xC8`, `0xFE5D` | Total fuel (low and high resolution) |
| `0xD11ECB`–`0xD11ED0` | Keypad button press and mode |

SCS receive timeouts are 5 s for all inputs except Dispatch, which is 10 s (`ScsRxTimeouts`) **[V]**.

### 3.3 Outgoing Interfaces

| Interface | Type | Producer | Trigger |
|---|---|---|---|
| `LpsSaJobMgrReqstChannelOutput` | JobMgr requests: 36 `LpsSaJobMgrReqstChannel::Command` kinds, plus 10 batched field writes (`LpsSaJobMgrReqstCommand::WRITE_TRUCK_ID/NAME/TARGET_WEIGHT`, `WRITE_MATERIAL_ID/NAME/DENSITY`, `WRITE_TAG1-4`) | Handlers, keypad, and `update()` (`WRITE_TARGET_TYPE` when the SEA status changes) | UI or keypad |
| `LpsSaWeighReqstChannelOutput` | WeighApp requests (27 kinds used: `ZERO`, `WRITE_WEIGH_RANGE`, `WRITE_CALIBRATION_WEIGHT`, `PUBLISH_*`, `WRITE_*_SENSOR_ID`, `RUN_TEST`, …) | Handlers, keypad | UI or keypad |
| `TotalsRequestOutput` | `LpsSaTotalsRequestInterfaceCommand` requests. Families: `CLEAR_*` (trip A/B, material/truck/tag totals, truck reports, printed reports), `PRINT_*` (all / today / previous day, truck ticket), `PUBLISH_*` (totals and ticket-history files), `USB_CMD_SAVE_{NEW,ALL,CANCEL}`, `USB_SAVE_PROGRESS` | Totals, ticket, and USB handlers | UI |
| `ListPostOutput` | List writes | List handlers | UI |
| `AutonomyConditionDiagnosticsRequestChannelOutput` | ACD request `SEA_LEVEL2_TEMP_INSTALL` (sent with `sendRequestWaitForTxData`) | `PayloadLevel2TempInstallCnfg_Wr` | UI |
| `CalibrationRequestUIOutput` | `CalibrationRequestUI` | Legacy `CAL*_Wr` | Service mode |
| `PrinterRequestOutput` | `SerialPrinterRequest` | Print totals | UI |
| `WritePrinterCnfgOutput` | Printer config | `PrinterCnfg_Wr` | UI |
| `DisplayStateOutput` | `LpsSaUIDisplayStateInterface` | [`postUpdate`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1782) | On change, on heartbeat or service-mode command, and at least every 5 s |
| `BEMSimStateOutput` | `LpsSaUIBEMSimStateInterface` | `postUpdate` | **Every cycle** (20 Hz) |
| `AisJhm2TxChannelOutput` | `AisJhm2TxChannel` | Legacy simple-cal commands, PayloadServiceDashboard handlers | UI |
| `DemoAppReqstChannelOutput` | `DemoAppReqstChannel` | `Demo_App_Inputs_Wr` | UI |
| SCS `MachineSNOutput` | `MachineSN` | `machineConfigCheck`, demo mode, `MM_Selected_MSN_Wr` | MSN change |
| `SystemRestartRequestOutput` | `GenericRequest` (requester `"AisJhm2DataServer"`) | Same as `MachineSNOutput` | MSN change |
| `DataLinkDataOutput` | `DataLinkData` (Cat-ext Security ID parameter) | `OperatorIdCnfg_Rd` (**a read request**) | UI polls the operator ID |
| Autonomy conditions | `BEMSimDerate`, `BEMSimLevelWarning` | `aisJhm2DataServer::executive` | BEM state-of-charge thresholds |
| **Raw SocketCAN `can0`** | Two 8-byte frames (layout below) | [`AisJhm2CANProcess::update`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2CANProcess.cpp#L170) | Every `round(100 ms / cycle period)` cycles (2 at 20 Hz) |
| NVM files | Boost binary archives via `sha1_ofstream` | `postUpdate`, `configure` | §8.1 |

**CAN frame layout and encoding [V]:**

| Frame | Bytes 0–2 | Bytes 3–5 | Byte 6 | Byte 7 |
|---|---|---|---|---|
| `0x700` | Truck weight | Bucket weight | Green-box length | Units code (15–19) |
| `0x701` | Remaining weight | `0xFF` | `0xFF` | `0xFF` |

- Each weight is a 6-character string, left-padded with spaces and packed two characters per byte.
- Character-to-nibble map: `0`–`9` → `0x0`–`0x9`, `.` → `A`, `*` → `B`, space → `C`, `-` → `D`, `,` → `E`.
- `0xCC…` marks an error or blank value.
- The code passes `0x8700`/`0x8701` to `CanPacket.msgId` with `extendedId=false`, while the comments say `0x700`/`0x701`. How `SocketCanUtil::convertToSocketFormat` treats bit 15 was not inspected. This document assumes the effective 11-bit IDs are `0x700`/`0x701` **[A]**.

### 3.4 External File Dependencies (Read)

- **ACD output files** (paths hard-coded) **[V]**: `/tmp/appdata/CPM/AutonomyConditionDiagnostics/`
  - `DetailedDiagnostics.json`
  - `AnalysisModuleECMSummary.json`
  - `AnalysisDisplayServiceDashboard.xml`
  - `ProductLinkServiceDashboard.xml`
- **Runtime-supplied JSON paths.** List, totals, ticket, and service-history paths come from ListMgr, Totals, or WeighApp responses. They are read under an advisory lock with `tes_common_ais::IFlocker` **[V]**.
- **MSN mapping file** `msn_linkage_mapping_au2020.json` **[V]**. Two-level lookup:
  - `msn.<prefix>[]` with `{firstSn, lastSn, config, factory}`
  - `config.<config>[]` with `{linkage, tool, internalMsn}`
- **Show/hide feature config.** The path comes from `MachineSpecificConfig.UI_SHOW_FEATURE_CONFIG_JSON_FILE_PATH` in `Robot_*.rb` (for example `UI_SHOW_FEATURE_CONFIG_MWL_950GC.json`) **[V]**.
- **Demo mode** reads `/opt/appdata/CPM/AisJhm2DataServer/nvm/PreviousMachineMSN` **[V]**.

### 3.5 Build and Link Dependencies **[V]**

- **Libraries:** `ais_task`, `ais_config`, `ais_log`, `ais_time`, `ais_simpleComms`, `hub_base`, `hub_compression`, `dbg_log`, Boost (signals, serialization, system, filesystem, thread), `ruby1.8` (config parser), `aisJhm2RequestProc`, `jhm2IpcServer`, `jhm2RequestProc`, `CPMOperatorIdList`, `socketCanBase`/`socketCanUtil`, `version`.
- **Compiler flags:** `-Werror -Wno-unused-function -Wno-maybe-uninitialized`.
- **Target:** aarch64 ELF (`readelf`).

### 3.6 Interface and Dependency Diagram

```mermaid
flowchart LR
  subgraph Clients
    UI["Display / browser UI<br/>(HTTP :8080 /CPM)"]
    CGI["jhm2CgiApp.cgi<br/>Jhm2RequestBuilder + Jhm2IpcClient"]
  end
  UI -->|"HTTP GET/POST<br/>requestType, paramsRequested,<br/>fileRequested, JSON body"| CGI
  CGI -->|"AF_UNIX @jhm2CgiLocalSocket<br/>serialized Jhm2ParamMsgRequest"| DSRV

  DSRV["aisJhm2DataServer<br/>(AisJhm2RequestProcessor)"]

  subgraph Payload["LPS-SA apps (SCS, some via ScsToRos2Bridge)"]
    JM["LpsSaJobMgrApp"]
    WA["LpsSaWeighApp"]
    TOT["LpsSaTotalsApp"]
    LM["LpsSaListMgrApp"]
    ACD["AutonomyConditionDiagnostics"]
    DEMO["DemoApp"]
    CAL["Calibration service"]
    PRN["SerialPrinter"]
    WOA["WorkOrderAssist"]
  end

  subgraph Platform["Platform / machine"]
    DL["DataLink (CDL PIDs)"]
    PN["PartNumbers"]
    CLK["ShmClock"]
    EDD["EventDiagnosticData"]
    RST["System restart manager"]
    MSN["MachineSN consumers<br/>(ScsToRos2Bridge to MachSerialNumApp)"]
    AC["Autonomy condition handling"]
    CAN0[("can0 / front dash")]
    FS[("NVM and tmp files")]
    UIS["LpsSaUI state consumers"]
  end

  DSRV <-->|"Reqst / Resp / Tx"| JM
  DSRV <-->|"Reqst / Resp / Tx"| WA
  DSRV <-->|"Request / Response / Totals / PrinterCnfg / USB"| TOT
  DSRV <-->|"Post / Notify / Tx"| LM
  DSRV <-->|"Request / Response / Tx (SEA)"| ACD
  DSRV -->|"DemoAppReqst"| DEMO
  DEMO -->|"DemoAppTx"| DSRV
  DSRV <-->|"CalibrationRequestUI / Response"| CAL
  DSRV -->|"PrinterRequest"| PRN
  WOA -->|"Settings, DispatchTx"| DSRV
  DL <-->|"DataLinkData"| DSRV
  PN --> DSRV
  CLK --> DSRV
  EDD --> DSRV
  DSRV -->|"GenericRequest restart"| RST
  DSRV -->|"MachineSN"| MSN
  DSRV -->|"BEMSimDerate, BEMSimLevelWarning"| AC
  DSRV -->|"0x700 / 0x701"| CAN0
  DSRV <-->|"boost binary, JSON, XML"| FS
  DSRV -->|"DisplayState, BEMSimState"| UIS
```

---

## 4. Data Flow

### 4.1 Threading Model

| Thread | Origin | What runs | Evidence |
|---|---|---|---|
| **Executive thread** | `CycleBasedExecutive::callbackDispatchThreadBody` at `cycleRate_hz` (20 Hz, `SCHED_RR` priority 1) | All application logic: `update()`, IPC `select`/`accept`/`read`/`write`, request handlers, `postUpdate()`, file I/O, CAN writes | **[V]** CycleBasedExecutive.cpp, TaskCore.cpp L317 |
| Heartbeat thread | `BasicTaskCore::heartbeatThread` | Framework liveness only | **[V]** TaskCore.cpp L399–406 |
| Channel notification context | AIS channel signal slots registered by the request helpers (`addNewDataSlot`) | `notifyTxInput`/`notifyResponseInput` copy the latest data under the helper's `mtx_` and signal a condition variable | **[V]** registration (LpsSaJobMgrRequestHelper.hpp L100–111). **[I]** The calling thread belongs to the AIS channel internals, which were not reviewed |

- **No application-created threads.** No `std::thread` or `pthread` usage was found in the application code **[V]**.
- **One thread owns the state.** All `AisJhm2RequestProcessor` state is touched only by the executive thread. The helper-internal buffers are the exception, and they are lock-protected.
- **`ShowHideConfig` mutex.** It has its own mutex, but every caller in this process is on the executive thread **[V]**.

**Blocking points on the executive thread [V]:**

| Call | Default timeout | Where |
|---|---|---|
| `autonomyConditionDiagnosticsHelper_.waitForTxData` | 1000 ms | `update()`, every cycle |
| `jobMgrHelper_.waitForTxData` | 1000 ms | `update()`, every cycle |
| `weighAppInf_.waitForTxData` | 250 ms | `update()`, every cycle |
| `listMgrRequestHelper_.waitForTxData` | 2000 ms | `update()`, every cycle |
| `*.sendRequestWaitForTxData`, `sendRequestWaitForResponse`, `sendRequestGetResponse` | 250–2000 ms | Inside request handlers and the keypad handler |
| `calUIClientInf_.waitForResponse` | 300 ms | Start step of `CAL*_Wr` |
| `sleep(1)` | 1 s | `MM_Selected_MSN_Wr` (L3674), demo-mode switch (L3922) |

`waitForTxData` returns immediately when the cached Tx data is at least as new as `nextTxTimePoint_`. It waits on the condition variable only after a request was just sent (`sendRequest` advances `nextTxTimePoint_`) or before the first data arrives **[V]** (LpsSaJobMgrRequestHelper.hpp L139–185). In steady state these calls are cheap. After a UI or keypad command, they can stall the 50 ms cycle by up to the timeout.

### 4.2 End-to-End Flows

**(a) Telemetry to UI (pull model).** The UI is never pushed to. Each cycle refreshes member caches, and requests are served from those caches.

```mermaid
flowchart LR
  subgraph Sources
    WTX["WeighApp Tx"]
    JTX["JobMgr Tx"]
    TOTI["Totals"]
    ACDT["ACD Tx (SEA)"]
    DLI["DataLink PIDs"]
    EDDI["EventDiagnosticData"]
    LRI["LoadRecord"]
  end
  subgraph Cycle["Executive cycle (50 ms)"]
    U["update()<br/>drain channels, wait on helpers"]
    C[("Member caches<br/>weighAppTxData_, jobMgrTxData_, totals_,<br/>displayState_, showHideConfig_,<br/>info/diag/eventState_, short lists")]
    S["Jhm2IpcServer.update()"]
    H["Handlers: select, format, unit-convert"]
    P["postUpdate()"]
  end
  WTX --> U
  JTX --> U
  TOTI --> U
  ACDT --> U
  DLI --> U
  EDDI --> U
  LRI --> U
  U --> C
  S --> H
  C --> H
  H -->|"JSON / XML string"| S
  S -->|"socket write"| CGI2["CGI, HTTP, UI"]
  C --> P
  P -->|"DisplayState, BEMSimState"| OUT1["SCS out"]
  P -->|"boost archives"| NVM[("storageRoot")]
  U -->|"PayloadInfo_t"| CANP["AisJhm2CANProcess to can0"]
```

**(b) Command from UI.**

1. The UI sends an HTTP POST. The CGI places the body in `commandRequested`.
2. The request crosses the IPC socket to `processCmdRequest`, which parses the JSON with `boost::property_tree::read_json`.
3. Each top-level key is dispatched to its mapped handler. Keys without a handler have their value collected into the legacy `calibstr` (string) or `calib` (float) vectors.
4. The handler publishes to the owning app through a helper. Most use `sendRequest` (non-blocking). Some use `sendRequestWaitForTxData` so the response reflects the new state.
5. `m_scsOutputs.send()` runs.

**(c) Machine configuration to internal MSN to restart** ([L5190–5335](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L5190)) **[V]**

1. DataLink tool (`0xD10321`) and linkage (`0xD10049`), plus `PartNumbers.ProductId` (8 characters or more), feed `machineConfig_`.
2. On any change, the task looks up the mapping JSON. The result is `CAT<internalMsn>`, or `NOT00000` if there is no match or an exception.
3. If the result differs from `machineMSN` (seeded from `Robot_*.rb` `MachineType.InternalMsn`), the task publishes `MachineSN` and arms a **5 s debounce**.
4. If nothing changes for 5 s, it publishes `GenericRequest(restart)` on `SystemRestartRequestOutput`. The timer is cleared only if `publish` succeeds.
5. In demo mode (`machineMSN == "CAT99999"`) this check is skipped until the demo timer expires.

**(d) BEM simulator.**

- **Cadence.** Every `updatePeriodSubCycles_` cycles (`rate_hz × 0.5 s`, which is 10 cycles at 20 Hz), total fuel used in litres (from DataLink) is fed to `BEMSimCnfgMgr::updateInfo` and then to `updateEvents`.
- **Event handoff.** The resulting set/clear flags are stored in public members. `aisJhm2DataServer::executive` consumes them **in the same cycle**, right after `update()` returns. It calls `setAutonomyCondition` or `clearAutonomyCondition` and resets each flag.
- **Thresholds.** Warning at 20.5 % and derate at 10.5 % **[V]** (BEMSimCnfgMgr.h).

**(e) Load record to frequent lists.**

- At most one `LpsSaLoadRecordChannel` is consumed per cycle (`if`, not `while`).
- Target weights, materials, trucks, and tags are added according to `targetType` (`SINGLE`, `SPLIT`, `BLEND_WEIGHT`, `BATCH`, `MIX`, `BLEND_LOADS`).
- The lists are persisted in `postUpdate()` when their `saveNeeded_` flag is set **[V]** (L1027–1093).

**(f) Diagnostics to UI pop-up bitmasks** ([`aisJhmPopUpRead`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1438)) **[V]**

The UI reads three 32-bit masks: `ActiveInfo_Rd`, `ActiveDiag_Rd`, and `ActiveEvent_Rd`. They are rebuilt from scratch whenever new `EventDiagnosticData` arrives. The WeighApp/JobMgr-derived bits are copied on every cycle.

| Mask | Source | Mapping |
|---|---|---|
| Info | Active CDL events | Tip-Off Assist CIDs 63038–63046, 63078, 63084 → `TOA_*` bits |
| Info | `weighAppTxData_.InfoState` | Reweigh, zero, and calibration bits are copied. Raise and lower stall bits are copied only in truck tip-off |
| Info | `jobMgrTxData_.storeRejected` | `PAYLOAD_STORE_REJECTED_NO_GBW` |
| Info | `m_jhm_dispatch_tx.commsWarningActive` | `DISPATCH_COMMUNICATION_LOSS` |
| Diag | Active CDL diagnostics (CID/FMI) | 350/351 → lift/tilt linkage sensor (FMI 3, 4, 8, 13)<br/>364/769 → lift head-end/rod-end pressure sensor (FMI 3, 4, 8)<br/>2183-13 → payload out of calibration<br/>967-14 → machine model not set<br/>247/2348 → J1939 DataLink 1/2<br/>248 → Cat DataLink<br/>3900-9 → Ethernet DataLink |
| Diag | `weighAppTxData_.DiagState` | `PAYLOAD_SYSTEM_NOT_INSTALLED` |
| Event | MID `0x41` events (category 2) | High/low ECU voltage, LFT not sealed, memory low/full, overload exceeded, BEMSim |
| Event | WeighApp `EventState` | `OVERLOAD_LIMIT_EXCEEDED` |
| Event | JobMgr pass count | `PAYLOAD_MEMORY_FULL` when `passCount >= AutoStorePassCount` and LFT is installed |

The enum also defines `TILT_RE_*`, `TILT_HE_*`, and `HYDRAULIC_OIL_TEMP_BAD` bits, but **no code ever sets them** **[V]**.

**(g) Feature licences (SEA) to UI show/hide** ([`update`](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L727) ≈L770–905) **[V]**

ACD publishes SEA status records with reason codes 149 (Level 1), 245 (Level 2), and 312 (LFT). The installed levels are cumulative:

- **L1** = Level 1 enabled
- **L2** = L1 and Level 2 enabled
- **LFT** = L2 and LFT enabled

`showHideReady_` becomes true once the LFT record arrives. Until then `UI_SHOW_FEATURE_CONFIG` returns `<Status>NotReady</Status>`.

When any status changes, and only for features the config marks `supported`, the task updates the show/hide flags:

| Condition | Effect |
|---|---|
| L2 installed | `installed` set on `PayloadRecipes`, `Lists`, `HornOnStore`, `PayloadMultiTask`, `PayloadManualAdd`, `PayloadAudibleWeight`, `PayloadSplitMode`, `SaveToUSB` |
| L2 installed | Automatic payload calibrations enabled, manual ones disabled. Otherwise manual calibrations follow L1 |
| L1 installed | Linkage sensor calibrations enabled when LFT is installed or the variant is `STANDALONE`. Disabled for `ADVANCED` without LFT |
| LFT installed | `PayloadLFT.installed` set. `DisplaySettingsUnitsOnly` set |
| L1 installed, Level 2 not permanently installed | `PayloadLevel2TempInstall` offered |
| L2 not installed | JobMgr receives `WRITE_TARGET_TYPE = 0` (single target) |

Other flag sources:

- `Printer.installed` comes from the printer config.
- `WorkOrderAssist.installed` comes from the dispatch settings.
- `BEMSim.enabled` comes from the BEM config.
- `DisplayBrightness.supported` toggles with the backlight PID's DSI.

---

## 5. Sequence Diagrams

### 5.1 Initialization and Startup

```mermaid
sequenceDiagram
  autonumber
  participant L as Launcher (autoRestart)
  participant TC as AIS BasicTask / TaskCore
  participant DS as aisJhm2DataServer
  participant RP as AisJhm2RequestProcessor
  participant DB as InterfaceDb and channels
  participant FS as Filesystem
  participant CAN as can0

  L->>TC: start aisJhm2DataServer --instance AisJhm2DataServer
  TC->>TC: load AisJhm2DataServer.rb (Interfaces, Parameters, ScsRxTimeouts, ScsTxRates)
  TC->>DS: getTaskImplementation() constructs static singleton
  Note over DS,RP: Members constructed - Jhm2IpcServer (fd = -1), AisJhm2RequestProcessor
  TC->>DS: initialize()
  DS->>RP: configure(TaskParser)
  RP->>RP: build param, cmd, file handler maps and install*Handlers()
  RP->>RP: read storageRoot, tempRoot, msnLinkageMappingAU2020Path, cycleRate_hz
  RP->>DB: m_scsInputs.initReadInterface(ScsRxTimeouts)
  RP->>DB: m_scsOutputs.initPublishInterface(ScsTxRates)
  RP->>DB: fetch or bind about 25 channels, start 6 request helpers
  RP->>CAN: can11bitProcess_.init(rate) - socket, filter, bind can0 (result ignored)
  RP->>DB: DataLinkData - add Cat-ext SecurityID param
  RP->>FS: create_directories(storageRoot, tempRoot)
  RP->>FS: load DisplaySettings.bin, TargetWeights.bin, 6 short lists, BEMSimCnfg.bin
  RP->>RP: MachineSpecificConfig - loadShowHideConfig, setWeightCapacity, BEMSim constants
  RP-->>DS: everythingOk
  alt configure returned false
    DS-->>TC: false (AIS_LOG_FATAL)
    TC->>TC: set shutdown condition, process exits
    L->>L: restart after 2 s
  else configure ok
    DS->>DS: read MachineType InternalMsn, Make, Model, Linkage into globals
    DS-->>TC: true (false if Make, Model or Linkage missing or empty)
    TC->>TC: createCycleBasedExecutive(20 Hz), heartbeat thread
  end
  Note over DS: IPC socket is not opened here - it is opened lazily in the first executive()
```

### 5.2 Normal Cycle with a Parameter Request

```mermaid
sequenceDiagram
  autonumber
  participant EX as CycleBasedExecutive (20 Hz)
  participant DS as aisJhm2DataServer
  participant RP as AisJhm2RequestProcessor
  participant H as Helpers (JobMgr, Weigh, ACD, ListMgr)
  participant IPC as Jhm2IpcServer
  participant CGI as jhm2CgiApp.cgi
  participant UI as Web UI

  EX->>DS: executive()
  DS->>RP: update()
  RP->>RP: m_scsInputs.update, ShmClock to TZ, Dispatch settings
  RP->>H: ACD waitForTxData (up to 1 s), SEA L1/L2/LFT to show/hide
  RP->>RP: drain PartNumbers, Totals, PrinterCnfg, DisplaySettings
  RP->>RP: processDataLinkInputs(), processKeypadInputs()
  RP->>RP: demo-mode check or machineConfigCheck()
  RP->>H: JobMgr waitForTxData (up to 1 s)
  RP->>RP: one LoadRecord to frequent lists
  RP->>H: Weigh waitForTxData (250 ms), ListMgr waitForTxData (2 s)
  RP->>RP: BEMSim scheduler, aisJhmPopUpRead()
  RP->>RP: can11bitProcess_.update(payloadInfo)
  DS->>DS: set or clear BEMSim autonomy conditions from flags raised in this update()
  UI->>CGI: GET requestType=ParameterRequest2 and paramsRequested=PayloadInfo,Heartbeat and did=7
  CGI->>IPC: connect, write serialized Jhm2ParamMsgRequest
  DS->>IPC: update(RP) with select timeout 0
  IPC->>IPC: accept, read up to 64000 bytes
  IPC->>RP: processRequest(string) - TypeRestorer - getResponse(req)
  RP->>RP: processParamRequest - each name to map handler or default handler
  RP-->>IPC: Jhm2ParamMsg (JSON_FORMAT_2)
  IPC->>CGI: write response, close
  CGI-->>UI: 200 application/json
  DS->>RP: postUpdate()
  RP->>RP: LFT marking, save settings, lists, BEMSim if dirty
  RP->>RP: publish DisplayState (change, heartbeat or 5 s) and BEMSimState (every cycle)
```

### 5.3 Commands with Side Effects (Store, Calibration, MSN Change)

```mermaid
sequenceDiagram
  autonumber
  participant UI as Web UI
  participant IPC as Jhm2IpcServer
  participant RP as AisJhm2RequestProcessor
  participant JM as JobMgr helper
  participant CAL as CalibrationUIClientInf
  participant SN as MachineSNOutput (SCS)
  participant RST as SystemRestartRequestOutput

  UI->>IPC: POST {"StoreReqstEnable":1}
  IPC->>RP: getResponse - processCmdRequest
  RP->>RP: read_json, key not in map, goes to calib vector
  RP->>JM: sendRequest(STORE) non-blocking
  RP-->>IPC: Jhm2CmdResponseMsg (no error params means success)

  UI->>IPC: POST CALID_Wr, CALCONTROL_Wr, CALINPUT_Wr, CALCOMMAND_Wr, CALSTEP_Wr
  IPC->>RP: processCmdRequest
  alt service mode and not (LFT installed and sealed)
    RP->>CAL: sendRequest(CalibrationRequestUI built from calibstr 0..4)
    opt step 1 and INIT action and CTRL_ENABLED
      RP->>CAL: waitForResponse up to 300 ms (blocks executive)
    end
  else gate fails
    RP-->>IPC: CannotExecute - Unknown Command
  end

  UI->>IPC: POST {"MM_Selected_MSN_Wr":"CAT12345"}
  IPC->>RP: processCmdRequest
  alt service mode, not sealed, value differs from machineMSN
    RP->>SN: publish MachineSN
    RP->>RP: sleep(1) blocks executive and IPC
    RP->>RST: GenericRequest(restart, AisJhm2DataServer)
  end
```

### 5.4 Error Handling, Recovery, and Shutdown

```mermaid
sequenceDiagram
  autonumber
  participant EX as Executive
  participant DS as aisJhm2DataServer
  participant IPC as Jhm2IpcServer
  participant RP as AisJhm2RequestProcessor
  participant TC as TaskCore
  participant L as Launcher

  EX->>DS: executive()
  alt IPC not initialized (first cycle or after a failure)
    DS->>IPC: initialize("jhm2CgiLocalSocket")
    IPC-->>DS: false on socket, bind or listen error
    DS->>DS: AIS_LOG_CRIT, retry next cycle (every 50 ms)
  else initialized
    DS->>IPC: update(RP)
    alt select or accept fails (not EWOULDBLOCK)
      IPC->>IPC: close listen fd, fd = -1, return false
      Note over DS: return value ignored - next cycle re-initializes
    else request cannot be served
      IPC->>RP: processRequest - getResponse returns null or format fails
      IPC->>IPC: log error, no write, close connection
      Note over IPC: client read returns 0 - CGI answers HTTP 500
    end
  end
  Note over RP: Missing upstream data - helpers return the last cache after timeout, SCS inputs apply rx timeouts
  Note over RP: Bad command JSON - CannotExecute response. MSN mapping exception - caught, NOT00000
  Note over DS: executive() always returns true - no self-termination path
  TC->>TC: SIGTERM or SIGINT sets shutdown condition (sigcatch)
  TC->>EX: stop and join executive
  TC->>DS: cleanup()
  DS->>RP: cleanup() stops calUI, totals, jobMgr, weigh, listMgr, ACD helpers
  TC->>TC: interface cleanup, InterfaceDb cleanup
  Note over DS,IPC: static destructors close the IPC listen fd and the CAN socket at exit
  L->>L: autoRestart after 2 s if the process exits
```

---

## 6. Class Diagram

```mermaid
classDiagram
  direction LR
  class Task {
    <<AIS framework>>
    +initialize() bool
    +executive() bool
    +cleanup() void
    +getTaskParser() TaskParser
    +setAutonomyCondition(cond)
    +clearAutonomyCondition()
  }
  class aisJhm2DataServer {
    -Jhm2IpcServer m_requestServer
    -AisJhm2RequestProcessor m_requestProc
    +initialize() bool
    +executive() bool
    +cleanup() void
  }
  class Jhm2IpcServer {
    -int m_socketFd
    -fd_set m_masterFdSet
    -char m_buf[64000]
    +initialize() bool
    +update(proc) bool
    +initialized() bool
    -serviceConnection(fd, proc) bool
  }
  class Jhm2RequestProcessor {
    <<abstract>>
    +processRequest(reqStr, resp) bool
    +processRequest(req, resp) bool
    +getEndpoint() string
    #configure(tp)* bool
    #update()* bool
    #getResponse(req)* Jhm2Msg
  }
  class AisJhm2RequestProcessor {
    +bool bemSimDerateSetEvent
    +bool bemSimDerateClrEvent
    +bool bemSimWarningSetEvent
    +bool bemSimWarningClrEvent
    +configure(tp) bool
    +update() bool
    +postUpdate() void
    +cleanup() void
    +getResponse(req) Jhm2Msg
    -processParamRequest(req, resp) bool
    -processCmdRequest(cmd, resp) bool
    -processFileRequest(req, resp) bool
    -processDataLinkInputs() void
    -processKeypadInputs() void
    -aisJhmPopUpRead() void
    -machineConfigCheck() void
    -getApplicationVariant() Variant
    -paramMsgRequestHandlerMap_
    -cmdMsgRequestHandlerMap_
    -fileMsgRequestHandlerMap_
  }
  class AisJhm2ScsInputs {
    +m_jhm_demo
    +m_jhm_payLoad
    +m_jhm_eddt
    +m_jhm_dispatch_tx
    +update() bool
    +initReadInterface(cs) bool
  }
  class AisJhm2ScsOutputs {
    +m_jhm_MachineSN
    +send() bool
    +initPublishInterface(cs) bool
  }
  class LpsSaUIDisplayState {
    <<interfaces lib>>
  }
  class AisJhm2DisplayState {
    +loadSettings(path) bool
    +saveSettings(path) bool
    +setWeightCapacity(cs) bool
  }
  class ShowHideConfig {
    -mutex mtx_
    -ptree tree_
    +load(path) bool
    +get(path) T
    +set(path, value) void
    +getSHA1() string
    +getSerializedContent() string
  }
  class AisJhm2FrequentList {
    +loadList(path) bool
    +saveList(path) bool
    +addNewListItem(name, id, val) void
    +getNextListItem(inc, name) bool
  }
  class AisJhm2TargetWtSelection {
    +loadTargetWeights(path) bool
    +saveTargetWeights(path) bool
    +addNewTargetWt(str, tonnes) void
    +getNextTargetWeight(inc, wt) bool
  }
  class AisJhm2CANProcess {
    -int socket_
    -uint8_t updatePeriod_
    +init(rateHz) bool
    +update(payloadInfo) void
    +sendTX(data, len, id) void
  }
  class BEMSimCnfgMgr {
    +BEMSimAlgorithm calc
    +BEMSimCnfgStorage cnfg
    +initialize() void
    +updateInfo() void
    +updateEvents(sw, cw, sd, cd) void
    +updateInfoScheduler() bool
  }
  class BEMSimAlgorithm
  class BEMSimCnfgStorage
  class Jhm2Msg {
    <<abstract>>
  }
  class Jhm2ParamMsg
  class Jhm2CmdResponseMsg
  class AisJhm2FileMsg {
    -string contents_
    +contents(s) string
    +getJson(out) bool
  }
  class Jhm2Param {
    <<abstract>>
  }
  class AisJhm2MultiParam {
    -params_ vector of unique_ptr
    +addParameter(param) void
  }
  class RequestHelpers {
    <<header-only, mutex and condvar>>
    LpsSaJobMgrRequestHelper
    LpsSaWeighAppInf
    LpsSaTotalsRequestHelper
    LpsSaListMgrRequestHelper
    AutonomyConditionDiagnosticsRequestHelper
    CalibrationUIClientInf
  }
  class OperatorIdListMgr

  Task <|-- aisJhm2DataServer
  aisJhm2DataServer *-- Jhm2IpcServer
  aisJhm2DataServer *-- AisJhm2RequestProcessor
  Jhm2RequestProcessor <|-- AisJhm2RequestProcessor
  Jhm2IpcServer ..> Jhm2RequestProcessor : processRequest
  AisJhm2RequestProcessor *-- AisJhm2ScsInputs
  AisJhm2RequestProcessor *-- AisJhm2ScsOutputs
  AisJhm2RequestProcessor *-- AisJhm2DisplayState
  LpsSaUIDisplayState <|-- AisJhm2DisplayState
  AisJhm2RequestProcessor *-- ShowHideConfig
  AisJhm2RequestProcessor *-- "6" AisJhm2FrequentList
  AisJhm2RequestProcessor *-- AisJhm2TargetWtSelection
  AisJhm2RequestProcessor *-- AisJhm2CANProcess
  AisJhm2RequestProcessor *-- BEMSimCnfgMgr
  BEMSimCnfgMgr *-- BEMSimAlgorithm
  BEMSimCnfgMgr *-- BEMSimCnfgStorage
  AisJhm2RequestProcessor *-- RequestHelpers
  AisJhm2RequestProcessor *-- OperatorIdListMgr
  AisJhm2RequestProcessor ..> Jhm2ParamMsg : creates
  AisJhm2RequestProcessor ..> Jhm2CmdResponseMsg : creates
  AisJhm2RequestProcessor ..> AisJhm2FileMsg : creates
  AisJhm2RequestProcessor ..> AisJhm2MultiParam : creates
  Jhm2Msg <|-- Jhm2ParamMsg
  Jhm2Msg <|-- Jhm2CmdResponseMsg
  Jhm2Msg <|-- AisJhm2FileMsg
  Jhm2Param <|-- AisJhm2MultiParam
```

### 6.1 Key Method Responsibilities

| Method | Location | Responsibility |
|---|---|---|
| `aisJhm2DataServer::initialize` | [aisJhm2DataServer.cpp L55](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/aisJhm2DataServer.cpp#L55) | Configures the processor. Reads `MachineType` into globals (`InternalMsn` is optional; `Make`, `Model`, and `Linkage` are fatal if missing or empty) |
| `aisJhm2DataServer::executive` | [aisJhm2DataServer.cpp L133](../../prod/infrastructure/aisJhm/aisJhm2/aisJhm2DataServer/aisJhm2DataServer.cpp#L133) | Fixed order: `update`, autonomy conditions, IPC init or serve, `postUpdate`. Always returns true |
| `AisJhm2RequestProcessor::configure` | [L231](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L231) | Handler registry, config, channel binding, persistence load, machine-specific setup. Accumulates `everythingOk` |
| `update` | [L727](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L727) | Input aggregation and derived state: SEA → show/hide, LFT constraints, demo mode, MSN, lists, BEM, pop-ups, CAN |
| `processDataLinkInputs` | [L1148](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1148) | Decodes PIDs. Settings sync is skipped while LFT is installed or its status is not yet known |
| `aisJhmPopUpRead` | [L1438](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1438) | Rebuilds the 32-bit Info/Diag/Event bitsets from active CIDs and the WeighApp/JobMgr bits |
| `postUpdate` | [L1782](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1782) | LFT descriptive marking. Persists dirty state. Publishes `DisplayState` and `BEMSimState` |
| `getResponse` | [L1887](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1887) | Routes by data key. Allocates the response with `new`; the framework deletes it |
| `processCmdRequest(const std::string&)` | [L3543](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L3543) | JSON parse, map dispatch, legacy positional chain, service-mode and LFT gating |
| `machineConfigCheck` | [L5190](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L5190) | Product ID + linkage + tool → internal MSN. Debounced restart |
| `getBucketWeightDisplayAccuracy` | [L5340](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L5340) | Maps `PayloadCalcMeth` bits 8–11 to 0 (`***`), 1 (live or latched), or 3 (green box) |
| `AisJhm2CANProcess::update` | [AisJhm2CANProcess.cpp L170](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2CANProcess.cpp#L170) | Rate-divides the cycle, then builds and writes the `0x700` and `0x701` frames |

---

## 7. Architecture Diagram: System Context

```mermaid
flowchart TB
  OP(["Operator / service technician"])
  DISP["Machine display or browser<br/>(LPS-SA web UI)"]
  WEB["HTTP server + jhm2CgiApp.cgi<br/>(:8080 /CPM/cgi-bin)"]
  DSRV["aisJhm2DataServer<br/>(CPM controller, AIS task, 20 Hz)"]
  APPS["LPS-SA apps<br/>JobMgr, WeighApp, Totals, ListMgr,<br/>ACD, DemoApp, WorkOrderAssist, Printer"]
  BR["ScsToRos2Bridge<br/>(SCS and ROS2)"]
  ROS["ROS2 ports<br/>(LpsSaJobMgrApp, MachSerialNumApp, ...)"]
  MACH["Machine ECMs<br/>(Cat DataLink)"]
  DASH["Front dash display<br/>(CAN 0x700 / 0x701)"]
  SYS["Platform services<br/>restart manager, clock, part numbers,<br/>autonomy conditions"]
  OP --> DISP --> WEB --> DSRV
  DSRV <--> APPS
  APPS <--> BR
  BR <--> ROS
  DSRV <--> BR
  MACH <-->|DataLinkData| DSRV
  DSRV --> DASH
  DSRV <--> SYS
```

The other requested diagrams are elsewhere in this document:

| Diagram | Section |
|---|---|
| Component architecture | §2.2 |
| Interface and dependency | §3.6 |
| End-to-end data flow | §4.2 |
| Sequence diagrams | §5 |
| UML class diagram | §6 |

---

## 8. Technical Observations

### 8.1 Configuration and Persistence

| Item | Source | Behaviour if absent or invalid |
|---|---|---|
| `storageRoot` / `tempRoot` | Task parameters | Defaults to `/tmp/AisJhm2DataServer/{storage,temp}`, which is **volatile** **[V]** |
| `cycleRate_hz` | Task parameters (20) | The processor default is 10. It drives the CAN period, the BEM scheduler, and the 5 s DisplayState period. The processor reads it **independently** of the AIS executive **[V]** |
| `msnLinkageMappingAU2020Path` | Task parameters | Only a warning at startup. Later lookups throw, are caught, and resolve to `NOT00000` (see risk 9) **[V]** |
| `ScsRxTimeouts` / `ScsTxRates` | `.rb` sections | Fatal (`everythingOk = false`) |
| `MachineSpecificConfig` | `Robot_*.rb` | A missing section is only logged. A missing weight capacity is fatal. Keys used:<br/>• `UI_SHOW_FEATURE_CONFIG_JSON_FILE_PATH`<br/>• `ScaleWeightCapacity`, or `LoaderBktPayldTrgtWt` × 1.4<br/>• `LegalForTradeSupported`<br/>• `HydOilTempOptional`<br/>• `BEMSimBatteryCapacity`, `BEMSimKsfc`, `BEMSimBatteryModel` |
| `MachineType` (`InternalMsn`, `Make`, `Model`, `Linkage`) | `Robot_*.rb` | `Make`, `Model`, `Linkage` missing or empty: fatal. `InternalMsn` is optional |
| NVM files in `storageRoot` | See list below | A load failure calls `reset()`. The `reset()` bodies of `AisJhm2DisplayState`, `AisJhm2FrequentList`, and `AisJhm2TargetWtSelection` are **empty**, so default-constructed state is kept **[V]** |

NVM files in `storageRoot`:

- `DisplaySettings.bin` (written as two copies with SHA1)
- `TargetWeights.bin`
- `{Truck,Material,Tag1-4}ShortList.bin`
- `BEMSimCnfg.bin`
- `PreviousMachineMSN`

### 8.2 Lifecycle Behaviour

- **Singleton.** The task object is a function-local static in `getTaskImplementation()`, so it is destroyed during static destruction at exit **[V]**.
- **Lazy IPC.** The IPC server is initialized in the first `executive()`. On failure it retries every cycle and logs `AIS_LOG_CRIT` each time, which can flood the log **[V]**.
- **IPC errors ignored.** The return value of `Jhm2IpcServer::update()` is ignored. After a `select` or `accept` failure the listen fd is closed and recreated on the next cycle **[V]**.
- **CAN init unchecked.** The result of `can11bitProcess_.init()` is **ignored**. A missing `can0` silently disables dash output, apart from per-send "Socket not open" errors **[V]**.
- **No self-termination.** `executive()` always returns true. After initialization, no condition stops the task **[V]**.
- **Cleanup.** `cleanup()` only stops the helpers (disconnecting their slots). Lists and settings are already persisted in `postUpdate()`. The IPC and CAN sockets are closed by destructors **[V]**.

### 8.3 Threading and Real-Time Considerations

- **Serialized, cycle-quantized requests.** One thread under `SCHED_RR` at 20 Hz handles everything. HTTP latency is at least the wait until the next `select`, up to about 50 ms, plus processing **[V]**.
- **Blocking inside the real-time executive** (§4.1):
  - helper waits of up to 2 s
  - `sleep(1)` in two command paths
  - synchronous reads of potentially large JSON/XML files under a lock

  Each stalls IPC service, the CAN broadcast, DisplayState, and BEMSim for its duration **[V]**.
- **Unconditional publish.** `BEMSimStateOutput` is published every cycle, whether or not it changed **[V]**.
- **Autonomy-condition handoff through public flags.** `update()` raises the BEM event flags and `executive()` applies them in the same cycle, so the conditions take effect immediately. The handoff relies on public mutable members of the processor instead of a callback or return value **[V]** (aisJhm2DataServer.cpp L139–161).

### 8.4 Resource Management

- **Response ownership.** Responses are allocated with raw `new`, and ownership passes to the framework. The TES `processRequest` deletes them on both the success path and the format-failure path **[V]**.
- **Child params.** `AisJhm2MultiParam` owns its children through `unique_ptr` **[V]**.
- **64 KB IPC limit.** Both sides use a fixed 64,000-byte buffer and a single `read()`. **Requests or responses larger than one `read()` are truncated.** File responses (totals, tickets, service history) are the most exposed. The server's non-blocking `write()` can also short-write **[V] (code)**. Actual field payload sizes were not measured **[A]**.
- **File locking.** File reads use `IFlocker` advisory locks **[V]**.

### 8.5 Error-Handling Mechanisms

| Mechanism | Where | Notes |
|---|---|---|
| `everythingOk` accumulation | `configure` | Logs every failure, then fails initialization as a whole |
| Caught exceptions | `fs::filesystem_error` (persistence load), `json_parser_error` (commands), `std::exception` (MSN map), `std::out_of_range` (CAN encode), `stoi` (heartbeat) | The executive has no top-level `try`. An uncaught exception from a handler, such as an unguarded `ptree::get<>`, would propagate into the executive thread **[I]** |
| In-band error payloads | File handlers, command responses | Transport success with an error body |
| Gating | Service mode, `!(LFT installed && sealed)`, `!legalForTradeInstalled_` | Applied in the legacy chain and selected handlers |
| Stale-data tolerance | Helpers return the last cache after a timeout. SCS inputs apply rx timeouts | No general "data stale" indicator is returned to the UI. Some params carry a DSI **[I]** |

#### 8.5.1 Command Gating Matrix **[V]**

"Not sealed" means `!(legalForTradeInstalled_ && LftSealStatus.sealed)`.

| Command(s) | Service mode required | LFT condition | Source |
|---|---|---|---|
| `CAL*_Wr`, `SetWeigh_LowLimit_Wr`, `CalibrationWeightEntry_Wr`, `MM_Selected_MSN_Wr` | Yes | Not sealed | Legacy chain, AisJhm2RequestProcessor.cpp |
| `SimpleCal*_Wr` | No | Not sealed | Legacy chain |
| `AutoStore_Wr` | No | LFT not installed | Legacy chain |
| `WeighCalibration_Wr`, `WeighConfiguration_Wr` | **No** (a code comment says the service dashboard is already a service UI) | Not sealed | AisJhm2PayloadServiceDashboard.cpp L243–280 |
| `LFTSealed_Wr` (seal or **unseal**) | Yes | None | AisJhm2LFT.cpp L156 |
| `LFTSensorIds_Wr`, `WorkToolInfo_Wr` | Yes | LFT not installed or not sealed | AisJhm2LFT.cpp L179, AisJhm2WorkTool.cpp L32 |
| One branch of `PayloadSettings_Wr` | Yes | Not sealed | AisJhm2RequestProcessor.cpp ≈L4834 |
| `Demo_App_Inputs_Wr` (can switch MSN and **restart**) | **No** | None | AisJhm2RequestProcessor.cpp L3898 |
| Operator buttons (Store, Zero, Clear, Reweigh, …), list, info, and totals commands | No | None | — |

### 8.6 Architectural Risks and Coupling (Observed)

1. **Very large class.** `AisJhm2RequestProcessor` has about 116 declared methods and about 70 data members across 12 translation units. Every feature can read and write all state. Features are separated by file only **[V]**.
2. **Two command-dispatch mechanisms; the legacy one is order-dependent and unchecked.** The handler map coexists with a positional legacy chain that depends on **JSON key order** **[V]** ([L3612–3648](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L3612)).
   - The code indexes `calibstr[0..4]` and `calib[0..1]` after ensuring only that element `[0]` exists.
   - `{"SimpleCalAdjWeight_Wr":"x"}` alone causes **out-of-bounds reads** of `calibstr[1]` and `calibstr[2]` (undefined behaviour).
   - `{"CALID_Wr":1}` alone, in service mode, reads `calibstr[1..4]` out of bounds.
   - `SetWeigh_LowLimit_Wr` reads `calib[1]` the same way.
   - Correct behaviour depends on the UI always sending the complete key set in the right order.
3. **Mapped-handler results are ignored.** For example, `processCmdRequestOperatorIdWr` always returns false, yet the command is reported as successful **[V]**.
4. **Side effects on read and command paths [V]:**
   - `OperatorIdCnfg_Rd` publishes on `DataLinkDataOutput`.
   - `Heartbeat` changes `displayState_` and forces a DisplayState publish.
   - `Demo_App_Inputs_Rd` extends the demo-mode timer.
   - Every command sets `MachineSN.m_status = 1` before it is processed ([L3546](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L3546)).
5. **Process-global mutable state.** `machineMSN` and `MM_Selected_*` are written by the task and read by the library. There are also unused globals `int msn; char *msn1;` in aisJhm2DataServer.cpp **[V]**.
6. **Function-local static.** `previousLFTDisabled` in `postUpdate()` ([L1786](../../prod/infrastructure/aisJhm/aisJhm2/AisJhm2RequestProcessor/AisJhm2RequestProcessor.cpp#L1786)) is shared by any instance, and compares a `bool` to a `uint8_t` **[V]**.
7. **Cross-component header reach-in.** The processor includes `apps/LpsSaListMgrApp/OperatorIdListMgr.hpp` by relative path **[V]**.
8. **Framework variant ambiguity.** The workspace contains two incompatible JHM2 IPC protocols: single-read (TES and the workspace build) and multipacket (SDK sysroot). Client and server must be deployed from the same flavour **[V] existence / [A] deployment**.
9. **Restart authority.** The task can request a **full system restart** from three paths **[V] code paths / [I] loop condition**:
   - automatic MSN resolution
   - `MM_Selected_MSN_Wr` (service mode)
   - the demo-mode toggle in `Demo_App_Inputs_Wr`, which has **no service-mode or LFT gate**

   A missing or mismatched mapping file yields `NOT00000`. If the configured `InternalMsn` is not updated after the restart, this could request a restart on every boot once inputs arrive.
10. **Hard-coded paths and interface names** **[V]:**
    - ACD output files
    - `PreviousMachineMSN`
    - `can0`
11. **Stale or inconsistent artefacts** **[V]:**
    - The class comment describes "PcmRemoteTask/curses".
    - Informational messages are logged with `log_error`.
    - `TestRecord` logs at `AIS_LOG_FATAL`.
    - Postman uses `LFTSensorIds` as a param, but the handler key is `LFTComponentIds`.
    - Postman uses `USBSave` as a param, but `USBSave` exists only as a command.
    - These methods are declared but **not defined**: `fetchMSNFromrb`, `fetchMchnMdlDataFrmFile`, `processCmdRequestSubtotalInfoWr`.
12. **Local trust boundary.** The IPC socket is in the abstract namespace and performs no peer-credential check. Any local process can issue commands, including calibration, restart, and LFT seal. Service-mode entry needs `ServicePassword_Wr` to match `settings_.serviceModeEnableCode` (`LpsSaUIDisplayState::enterServiceModeEnableCode` in `common/interfaces/LpsSaUI/DisplayState.hpp`), followed by `ServiceMode_Wr:true`. A wrong code also exits service mode. DataLink PID `0xD1000E = 0x000C` **forces** service mode with no code (`enterServiceMode(true)`). Several service writes are not gated by service mode at all (§8.5.1) **[V] code / [I] threat relevance**.

### 8.7 Design Characteristics Present in the Implementation

- **Fast dispatch.** The three handler maps give O(1) lookup, and the partial-class files keep the feature code navigable.
- **Decoupled UI load.** The pull-based UI is served from per-cycle caches, so HTTP load does not affect upstream app rates.
- **Centralized LFT enforcement.** Legal-For-Trade rules live in `update()`, `processDataLinkInputs()`, and the command gates. They force standard precision, block DataLink unit sync, and disable verification mode when LFT is not installed.
- **Cheap feature-config refresh.** The show/hide SHA1 in the heartbeat lets the UI refetch the feature config only when it changes.
- **Link-time variant selection.** ADV vs SA is chosen at link time without `#ifdef`s.

---

## 9. Verified vs Assumed Summary

| Topic | Status |
|---|---|
| Task lifecycle, cycle order, handler maps, channel names, NVM files, CAN layout, MSN logic, helper timeouts | **Verified** in source and config |
| Linked JHM2 IPC and processor implementation (TES single-read) | **Verified** via the binary's DWARF include paths and library symbol/string inspection |
| Which `.so` is loaded on target; which HTTP server hosts the CGI | **Assumed** (deployment) |
| Effective CAN identifier (`0x8700` passed, `0x700` intended) | **Assumed**, pending review of `SocketCanUtil` |
| Thread that invokes channel slots | **Inferred** (AIS channel internals not reviewed) |
| Field payload sizes relative to the 64 KB IPC limit | **Not measured** |
| Command gating, pop-up mapping, SEA → show/hide rules | **Verified** in source |
| Behaviour of the production UI (which params and commands it actually sends) | **Not analysed**: the UI source is not in this repository. The Postman collection is the only client-side evidence |
