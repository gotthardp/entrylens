// SPDX-License-Identifier: MPL-2.0
import { Badge, Empty, Table, theme } from "antd";
import { WarningFilled } from "@ant-design/icons";
import { Link } from "react-router";
import type { RoomOccupancy } from "../api/client";
import { useAdmin } from "../api/queries";
import { roomColor, type Line } from "../occupancyChart";
import { byNumber, byText, sortDirections } from "../sort";
import { counted } from "../text";
import Toggle from "./Toggle";

/**
 * The occupancy and the entries of each of `rooms` (as the server sorts them, by name), which show
 * or hide the room's lines in the chart; with the failed sensors and the crowded rooms marked.
 */
export default function RoomOccupancyTable(props: {
  rooms: RoomOccupancy[] | undefined;
  loading: boolean;
  isShown: (room: number, line: Line) => boolean;
  onToggle: (room: number, line: Line) => void;
}) {
  const { rooms = [], loading, isShown, onToggle } = props;
  const { token } = theme.useToken();
  const admin = useAdmin();
  // Colours follow the rooms sorted by name, as in the chart; every listed room has one.
  const colors = new Map(rooms.map((r, i) => [r.id, roomColor(i).borderColor]));
  return (
    <Table
      rowKey="id"
      size="small"
      loading={loading}
      dataSource={[...rooms].sort(
        (a, b) => b.occupancy - a.occupancy || a.name.localeCompare(b.name),
      )}
      pagination={false}
      sortDirections={sortDirections}
      locale={{
        emptyText: (
          <Empty
            description={
              admin
                ? "No rooms yet - add them on the Configuration page"
                : "No rooms yet"
            }
          />
        ),
      }}
      columns={[
        {
          title: "Room",
          dataIndex: "name",
          sorter: byText((room) => room.name),
          render: (name: string, room) => {
            const badge = (
              <Badge
                count={room.failed_sensors}
                title={counted(room.failed_sensors, "failed sensor")}
                color={token.colorError}
                size="small"
                offset={[6, 0]}
              >
                {name}
              </Badge>
            );
            return room.failed_sensors > 0 && admin ? (
              <Link
                to="/admin"
                title="Show the doorways with a fault or no report"
                style={{ color: "inherit" }}
              >
                {badge}
              </Link>
            ) : (
              badge
            );
          },
        },
        {
          title: "Occupancy",
          dataIndex: "occupancy",
          align: "right",
          sorter: byNumber((room) => room.occupancy),
          // As listed: the fullest first, then by name.
          defaultSortOrder: "descend",
          render: (value: number, room) => (
            <Badge
              count={
                room.crowded && (
                  <WarningFilled
                    title="Over the occupancy threshold"
                    style={{ color: token.colorError }}
                  />
                )
              }
              offset={[-2, 2]}
              // The badge sets line-height 1, which would shrink the number.
              styles={{ root: { lineHeight: "inherit" } }}
            >
              <Toggle
                value={value}
                color={colors.get(room.id)!}
                shown={isShown(room.id, "occupancy")}
                onToggle={() => onToggle(room.id, "occupancy")}
              />
            </Badge>
          ),
        },
        {
          title: "Entries today",
          dataIndex: "entries",
          align: "right",
          sorter: byNumber((room) => room.entries),
          render: (value: number, room) => (
            <Toggle
              dashed
              value={value}
              color={colors.get(room.id)!}
              shown={isShown(room.id, "entries")}
              onToggle={() => onToggle(room.id, "entries")}
            />
          ),
        },
      ]}
    />
  );
}
