// SPDX-License-Identifier: MPL-2.0
import { Table } from "antd";
import { useRooms } from "../api/queries";
import { byNumber, byText, sortDirections } from "../sort";
import EditButton from "./EditButton";

/** The rooms with their occupancy thresholds. */
export default function RoomTable() {
  const rooms = useRooms();
  return (
    <Table
      size="small"
      rowKey="id"
      loading={rooms.isPending}
      dataSource={rooms.data}
      pagination={false}
      sortDirections={sortDirections}
      columns={[
        {
          title: "Name",
          dataIndex: "name",
          sorter: byText((r) => r.name),
          defaultSortOrder: "ascend",
        },
        {
          title: "Occupancy threshold",
          dataIndex: "threshold",
          align: "right",
          // No threshold counts as the highest: no limit.
          sorter: byNumber((r) => r.threshold, Infinity),
        },
        {
          key: "edit",
          align: "right",
          render: (_, room) => <EditButton to={`/admin/rooms/${room.id}`} />,
        },
      ]}
    />
  );
}
