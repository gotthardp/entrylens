// SPDX-License-Identifier: MPL-2.0
import { Alert, Col, Result, Row, Spin } from "antd";
import { useParams } from "react-router";
import { useDoorways, useRoomOccupancy, useRooms } from "../api/queries";
import RawTable from "../components/RawTable";
import RoomForm from "../components/RoomForm";
import { exactSeconds } from "../time";

/**
 * The occupancy values of the room `id`, newest first: after each passage interval in which people
 * entered or left it, counted since local midnight.
 */
function RecentOccupancy(props: { id: number }) {
  return (
    <RawTable
      title="Occupancy"
      query={useRoomOccupancy(props.id)}
      rowKey="timestamp"
      columns={[
        { title: "Report time", dataIndex: "timestamp", render: exactSeconds },
        { title: "Occupancy", dataIndex: "count", align: "right", width: 100 },
      ]}
    />
  );
}

/**
 * Edits the room `/admin/rooms/{id}`, beside its occupancy, or creates one at
 * `/admin/rooms/new`.
 */
export default function RoomDetails() {
  const params = useParams();
  const id = params.id === undefined ? undefined : Number(params.id);

  const rooms = useRooms();
  const doorways = useDoorways();
  const room = rooms.data?.find((r) => r.id === id);

  // With the data loaded, a reload that fails keeps the form, and what was typed in it.
  if (!rooms.data || !doorways.data) {
    const error = rooms.error ?? doorways.error;
    return error ? <Alert type="error" title={error.message} /> : <Spin />;
  }
  if (id !== undefined && !room)
    return <Result status="404" title="Unknown room" />;

  const used = doorways.data.some(
    (d) => d.inside_room === id || d.outside_room === id,
  );
  return (
    <Row gutter={[12, 12]}>
      <Col xs={24} lg={16}>
        <RoomForm room={room} used={used} returnTo="/admin?tab=rooms" />
      </Col>
      {room && (
        <Col xs={24} lg={8}>
          <RecentOccupancy id={room.id} />
        </Col>
      )}
    </Row>
  );
}
