// SPDX-License-Identifier: MPL-2.0
import { Table, theme } from "antd";
import { useDoorways, useRooms } from "../api/queries";
import { byNumber, byText, sortDirections } from "../sort";
import { ago, exact, useMinuteTick } from "../time";
import EditButton from "./EditButton";

/** Descriptions of the bits of the fault code a sensor reports (firmware DESIGN.md Section 4.4). */
const FAULTS: Record<number, string> = {
  0: "Flash memory or sensor image",
  1: "Distance sensor",
  2: "NFC tag",
  7: "Restarted by the watchdog",
};

/** The bit of an obstructed view in the view code a sensor reports. */
const VIEW_OBSTRUCTED = 0x80;

/** The descriptions of the bits set in a fault code, and an obstructed view; empty for none. */
function faultText(code: number, viewCode: number) {
  const faults = [];
  for (let bit = 0; bit < 8; bit++) {
    if (code & (1 << bit))
      faults.push(FAULTS[bit] ?? `Unknown fault ${1 << bit}`);
  }
  if (viewCode & VIEW_OBSTRUCTED) faults.push("View obstructed");
  return faults.join(", ");
}

/** The doorways with their rooms and the status of their sensors. */
export default function DoorwayTable() {
  const { token } = theme.useToken();
  const rooms = useRooms();
  const doorways = useDoorways();
  const roomName = (id: number | null | undefined) =>
    rooms.data?.find((r) => r.id === id)?.name ?? "";
  useMinuteTick();
  // A value of the sensor status, red when it is beyond its limit; the tooltip gives `detail`
  // (e.g. the exact time) and why it is red.
  const status = (text: string, bad: boolean, why: string, detail?: string) => (
    <span
      style={bad ? { color: token.colorError } : undefined}
      title={[detail, bad && why].filter(Boolean).join("\n") || undefined}
    >
      {text}
    </span>
  );

  return (
    <Table
      size="small"
      rowKey="id"
      loading={doorways.isPending || rooms.isPending}
      dataSource={doorways.data}
      pagination={false}
      scroll={{ x: "max-content" }}
      sortDirections={sortDirections}
      columns={[
        {
          title: "DevEUI",
          dataIndex: "dev_eui",
          sorter: byText((d) => d.dev_eui),
        },
        {
          title: "Inside room",
          key: "inside",
          render: (_, d) => roomName(d.inside_room),
          sorter: byText((d) => roomName(d.inside_room)),
          // As listed: by inside room, then by outside room.
          defaultSortOrder: "ascend",
        },
        {
          title: "Outside room",
          key: "outside",
          render: (_, d) => roomName(d.outside_room),
          // The outside corridor (no room) first.
          sorter: byText((d) => roomName(d.outside_room)),
        },
        {
          title: "Note",
          dataIndex: "note",
          sorter: byText((d) => d.note),
        },
        {
          title: "Fault",
          key: "fault",
          // An obstructed view after no fault, before the hardware faults.
          sorter: byNumber((d) =>
            d.fault !== 0 ? 1 + d.fault : d.view_code & VIEW_OBSTRUCTED ? 1 : 0,
          ),
          render: (_, d) => (
            <span style={{ color: token.colorError }}>
              {faultText(d.fault, d.view_code)}
            </span>
          ),
        },
        {
          title: "Voltage",
          key: "voltage",
          align: "right",
          // No report yet counts as the lowest.
          sorter: byNumber((d) => d.voltage_mv),
          render: (_, d) =>
            d.voltage_mv != null &&
            status(
              `${(d.voltage_mv / 1000).toFixed(2)} V`,
              d.low_voltage,
              "Below the lowest acceptable input voltage",
            ),
        },
        {
          title: "Firmware",
          key: "firmware",
          sorter: byText((d) => d.firmware),
          render: (_, d) =>
            d.firmware != null &&
            status(
              d.firmware,
              d.outdated_firmware,
              "Outdated, update it with the Android app",
            ),
        },
        {
          title: "Last passage",
          key: "passage",
          // "never" counts as the oldest.
          sorter: byNumber((d) => d.last_passage),
          render: (_, d) =>
            status(
              ago(d.last_passage),
              d.no_passage,
              "No passage within the configured period",
              exact(d.last_passage),
            ),
        },
        {
          title: "Last report",
          key: "report",
          sorter: byNumber((d) => d.last_report),
          render: (_, d) =>
            status(
              ago(d.last_report),
              d.no_report,
              "No sensor report within the configured period",
              exact(d.last_report),
            ),
        },
        {
          key: "edit",
          align: "right",
          render: (_, d) => <EditButton to={`/admin/doorways/${d.id}`} />,
        },
      ]}
    />
  );
}
