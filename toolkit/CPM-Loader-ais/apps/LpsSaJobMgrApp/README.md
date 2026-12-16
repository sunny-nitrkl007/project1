# LpsSaJobMgrApp - Channel-Wise Architecture & ROS2 Migration Summary

## Overview

`LpsSaJobMgrApp` is the core job and task management application for the Loader Payload System (LPS). It manages truck loading passes, tare/payload calculations, load records, tickets, simple calibration, and machine/operator workflows.

This application has been migrated from legacy **AIS SCS (Shared Memory Communication Service)** to **ROS2 / DDS** communication using `ros2wrapper` (`RosInputInterface` and `RosOutputInterface`).

---

## Job Manager ROS 2 bag test

Recording and playback settings in `ros2_config/LpsSaJobMgrApp.yaml` take
effect at application startup, not dynamically. For recording live output,
disable playback, enable recording, and select topics as described below.
Set `rosbag.enabled` to true and select any of the ten input topics in
`rosbag.record_topics`. A separate subscription records messages in its callback;
the existing polling subscription and `get()` behavior are unchanged. The two
subscriptions have independent DDS histories, so the recorded messages need not
exactly match those consumed by Job Manager. The callback runs on the Job Manager
executor, and serialization and disk writes can affect application timing.

Select any of the six output topics in `rosbag.output_record_topics` to record
successfully published live output in the same session. Output recording runs
synchronously in `publish()` and may affect application timing. It does not
record playback messages; if both features are enabled for a topic, live output
is suppressed during playback, so use separate recording and playback runs.

Each start creates a unique session directory under `rosbag.output_dir` and one
MCAP bag directory per selected input or output topic. An absent topic produces no messages;
an invalid or unselected topic does not prevent other topics or the application
from running. Bag creation and recording failures are logged and are non-fatal.
Stop the application gracefully before examining bag metadata. Monitor storage:
there is no automatic size limit or retention. The configured recording and
playback directories are under `/opt/appdata/CPM/LpsSaJobMgrApp/rosbags`;
verify the target's persistence and available space before testing.

For output playback, enable `rosbag_playback_enabled`, select output topics in
`rosbag.playback_topics`, and place existing MCAP bags beneath
`rosbag_playback_path` using a subdirectory for each selected output topic:
`lps_sa_job_mgr_tx_channel`, `lps_sa_job_mgr_debug_channel`,
`lps_sa_job_mgr_resp_channel`, `output_channel`, `lps_sa_weigh_reqst_channel`,
and `lps_sa_load_record_channel`. Each bag must contain messages with the matching
topic name and type. To test, set `rosbag.enabled: true`, choose an output in
`rosbag.output_record_topics`, and set `rosbag_playback_enabled: false`.
After traffic has been generated, stop Job Manager gracefully and copy the
complete closed output-topic directory (including `metadata.yaml` and MCAP
files) from the selected session to `rosbag_playback_path` under the same topic
name. Confirm metadata has a nonzero message count. Then disable recording,
enable playback, select that topic in `rosbag.playback_topics`, and restart.
Unselected topics and topics with missing,
empty or incompatible bags stay live; unknown entries are logged and ignored.
An empty `rosbag.playback_topics` list selects no outputs. If the parameter is
absent, all six outputs are selected for compatibility with existing configs.
Playback publishes on the existing output publisher using a
timer, suppresses the corresponding live output while active, and resumes live
output at end of bag or on error. Topic playback starts independently and is not
globally synchronized. Callback timing, QoS and executor load can affect timing.

**Use playback only in an isolated test environment.** Replayed output can contain
machine commands, and other publishers may still publish on the same topics.
For ECM validation, compare behavior with bags disabled, then enable one input
and verify a nonzero count in the closed bag. Repeat with all selected inputs,
monitor PID, logs, cycle timing and available storage, and test missing/unwritable
paths. Validate each output playback independently with a known matching bag.

---

## Summary of Channel-Wise Changes

Below is the exhaustive list of all communication channels used by `LpsSaJobMgrApp`, detailing previous AIS SCS implementations versus the updated ROS2 interfaces.

| Channel Name | Direction | Old Implementation (AIS SCS) | New Implementation (ROS2) | Topic / Message Type | Summary of Changes |
|---|---|---|---|---|---|
| **`LpsSaJobMgrTxChannel`** | Output | `LpsSaJobMgrTxChannelOutput* LpsSaJobMgrScsTxOut` (via `InterfaceDb::fetch`) | `RosOutputInterface<job_mgr_interfaces::msg::LpsSaJobMgrTxChannel>* LpsSaJobMgrTxRosOut_` | `lps_sa_job_mgr_tx_channel`<br>`job_mgr_interfaces::msg::LpsSaJobMgrTxChannel` | Migrated Job Manager telemetry to ROS2. Implemented `convertJobMgrTxToRos()` to map weights, truck/material IDs, target configurations, calibration parameters, and operational modes into ROS2 messages. |
| **`LpsSaJobMgrReqstChannel`** | Input | `LpsSaJobMgrReqstChannelInput*` (via `InterfaceDb::bind`) | `RosInputInterface<cpm_common_interfaces::msg::LpsSaJobMgrReqstChannel>* LpsSaJobMgrReqstIn` | `lps_sa_job_mgr_reqst_channel`<br>`cpm_common_interfaces::msg::LpsSaJobMgrReqstChannel` | Subscribes to incoming commands and workflow requests (target weights, truck resets, ticket changes, zeroing) over ROS2. |
| **`LpsSaJobMgrRespChannel`** | Output | `LpsSaJobMgrRespChannelOutput*` (via `InterfaceDb::fetch`) | `RosOutputInterface<job_mgr_interfaces::msg::LpsSaJobMgrRespChannel>* LpsSaJobMgrRespChannelOutput_` | `lps_sa_job_mgr_resp_channel`<br>`job_mgr_interfaces::msg::LpsSaJobMgrRespChannel` | Transmits request acknowledgements, return codes, and error statuses for requested commands via ROS2. |
| **`LpsSaJobMgrDebugChannel`** | Output | `LpsSaJobMgrDebugChannelOutput* LpsSaJobMgrScsDebugOut` (via `InterfaceDb::fetch`) | `RosOutputInterface<job_mgr_interfaces::msg::LpsSaJobMgrDebugChannel>* LpsSaJobMgrDebugRosOut_` | `lps_sa_job_mgr_debug_channel`<br>`job_mgr_interfaces::msg::LpsSaJobMgrDebugChannel` | Publishes internal debug metrics, pass tracker state machine status, and Tip-Off Assist activation counts. |
| **`SwitchInputScs`** | Input | `SwitchInputScsInput* LpsSaSwitchInput` (via `InterfaceDb::fetch`) | `RosInputInterface<job_mgr_interfaces::msg::SwitchInputScs>* LpsSaSwitchInput` | `switch_input_scs`<br>`job_mgr_interfaces::msg::SwitchInputScs` | Migrated physical switch inputs to ROS2. Updated store button detection to check `stg_values[3].value == STG::CLOSED` (STG4). |
| **`OutputChannel`** | Output | `OutputChannelOutput* LpsSaOutputChannelOut` (via `InterfaceDb::fetch`) | `RosOutputInterface<job_mgr_interfaces::msg::OutputChannel>* LpsSaOutputChannelRosOut_` | `output_channel`<br>`job_mgr_interfaces::msg::OutputChannel` | Migrated horn on store and discrete output activations to ROS2 message commands (`OutputCmd`). |
| **`AisJhm2TxChannel`** | Input | `AisJhm2TxChannelInput*` (via `InterfaceDb::bind`) | `RosInputInterface<cpm_common_interfaces::msg::AisJhm2TxChannel>* AisJhm2TxInput` | `ais_jhm2_tx_channel`<br>`cpm_common_interfaces::msg::AisJhm2TxChannel` | Receives Job Handler Module 2 dispatch updates to reset and clear simple calibration cache (`simpleCal_.eraseAll()`). |
| **`LpsSaUIDisplayStateInterface`** | Input | `LpsSaUIDisplayStateInterfaceInputChannel* displayStateInput_` (via `InterfaceDb::bind`) | `RosInputInterface<cpm_common_interfaces::msg::LpsSaUIDisplayStateInterface>* displayStateInputRos_` | `lps_sa_ui_display_state_interface`<br>`cpm_common_interfaces::msg::LpsSaUIDisplayStateInterface` | Reads display state and verification mode flags (`in_verification_mode`) to place Job Manager in Standby mode during verification. |
| **`ShmClockInput`** | Input | `ShmClockInput* ShmClockInputScs` (via `InterfaceDb::fetch`) | `RosInputInterface<cpm_common_interfaces::msg::ShmClockInput>* ShmClockInputRos` | `shm_clock_input`<br>`cpm_common_interfaces::msg::ShmClockInput` | Reads Service Hour Meter (SHM), UTC offset, and timezone info over ROS2 to update local clocks and load record timestamps. |
| **`DataLinkData`** | Input | `DataLinkDataInput* dataLinkDataInput_` (via `InterfaceDb::bind`) | `RosInputInterface<job_mgr_interfaces::msg::DataLinkData>* dataLinkDataInputRos_` | `data_link_data`<br>`job_mgr_interfaces::msg::DataLinkData` | Ingests CAN/J1939 datalink PIDs for store button triggers (`0xD1182A`), tipoff assist (`0xD118CE`), and manual add (`0xD11890`). |
| **`LpsSaLoadRecordChannel`** | Output | `LpsSaLoadRecordChannelOutputChannel* loadRecordOutputChannel_` (via `InterfaceDb::fetch`) | `RosOutputInterface<job_mgr_interfaces::msg::LpsSaLoadRecordChannel>* loadRecordOutputChannel_` | `lps_sa_load_record_channel`<br>`job_mgr_interfaces::msg::LpsSaLoadRecordChannel` | Publishes finalized load records upon store. Implemented `convertLoadRecordToRos()` to serialize full load records, including subtotals, passes, timestamps, and weights. |
| **`AutonomyConditionDiagnosticsTxChannel`** | Input | `AutonomyConditionDiagnosticsTxInterfaceInputChannel* autonomyConditionDiagnosticsTxInputChannel_` (via `InterfaceDb::fetch`) | `RosInputInterface<cpm_common_interfaces::msg::AutonomyConditionDiagnosticsTxChannel>* autonomyConditionDiagnosticsTxInputRos_` | `autonomy_condition_diagnostics_tx_channel`<br>`cpm_common_interfaces::msg::AutonomyConditionDiagnosticsTxChannel` | Inspects Software Enabled Attachment (SEA) feature licenses for Level 1 Essentials (149), Level 2 Pro (245), and Legal-For-Trade (312). |
| **`EventDiagnosticData`** | Input | `EventDiagnosticDataInput* eddtInputChannel_` (via `InterfaceDb::bind`) | `RosInputInterface<job_mgr_interfaces::msg::EventDiagnosticData>* eddtInputRos_` | `event_diagnostic_data`<br>`job_mgr_interfaces::msg::EventDiagnosticData` | Monitors diagnostic fault codes and event IDs to identify memory-full conditions and track active Tip-Off Assist EIDs. |
| **`LpsSaWeighReqstChannel`** | Output | Dual-publishing via `LpsSaWeighScsReqstOut` and `DDSWeighAppInf` | Dedicated ROS2 interface via `DDSWeighAppInf` | `lps_sa_weigh_reqst_channel`<br>`cpm_common_interfaces::msg::LpsSaWeighReqstChannel` | Removed obsolete raw SCS dual-publish fallback; all requests to WeighApp are routed exclusively over DDS/ROS2. |

---

## Build System (`SConscript`) Changes

- Updated `CPPPATH` discovery for ROS2 wrappers to cleanly reference `TES-common-ais/prod/common/ros2wrapper`.
- Configured compilation against `Conan Lyrical` and `ros2_models` libraries.
