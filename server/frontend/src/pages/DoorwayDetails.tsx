// SPDX-License-Identifier: MPL-2.0
import { Alert, Col, Result, Row, Spin } from "antd";
import { useParams } from "react-router";
import { useDoorways, usePassages, useRooms } from "../api/queries";
import DoorwayForm from "../components/DoorwayForm";
import RawTable from "../components/RawTable";
import { exactSeconds } from "../time";

/**
 * The passage intervals of the doorway `id`, as its sensor reported them, newest first; also the
 * reports without passages in which it had blind zones.
 */
function RecentPassages(props: { id: number }) {
  return (
    <RawTable
      title="Passages"
      query={usePassages(props.id)}
      rowKey="interval_end"
      columns={[
        {
          title: "Report time",
          dataIndex: "interval_end",
          render: exactSeconds,
        },
        { title: "In", dataIndex: "inbound", align: "right", width: 60 },
        { title: "Out", dataIndex: "outbound", align: "right", width: 60 },
        {
          title: "Blind zones",
          dataIndex: "blind_zones",
          align: "right",
          width: 100,
          // The sensor reports at most 63, also for all 64 zones.
          render: (zones: number) => (zones === 63 ? "63+" : zones),
        },
      ]}
    />
  );
}

/**
 * Edits the doorway `/admin/doorways/{id}`, beside its passages, or creates one at
 * `/admin/doorways/new`.
 */
export default function DoorwayDetails() {
  const params = useParams();
  const id = params.id === undefined ? undefined : Number(params.id);

  const rooms = useRooms();
  const doorways = useDoorways();
  const doorway = doorways.data?.find((d) => d.id === id);

  // With the data loaded, a reload that fails keeps the form, and what was typed in it.
  if (!rooms.data || !doorways.data) {
    const error = rooms.error ?? doorways.error;
    return error ? <Alert type="error" title={error.message} /> : <Spin />;
  }
  if (id !== undefined && !doorway)
    return <Result status="404" title="Unknown doorway" />;

  return (
    <Row gutter={[12, 12]}>
      <Col xs={24} lg={16}>
        <DoorwayForm doorway={doorway} rooms={rooms.data} returnTo="/admin" />
      </Col>
      {doorway && (
        <Col xs={24} lg={8}>
          <RecentPassages id={doorway.id} />
        </Col>
      )}
    </Row>
  );
}
