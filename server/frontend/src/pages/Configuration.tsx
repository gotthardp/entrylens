// SPDX-License-Identifier: MPL-2.0
import { Alert, Button, Card, Col, Row, Tabs, Tooltip } from "antd";
import { PlusOutlined } from "@ant-design/icons";
import { useNavigate, useSearchParams } from "react-router";
import { useDoorways, useRooms } from "../api/queries";
import BackTitle from "../components/BackTitle";
import DoorwayTable from "../components/DoorwayTable";
import RoomTable from "../components/RoomTable";

/** The Configuration page (`/admin`), with the Doorways and Rooms tabs. */
export default function Configuration() {
  const navigate = useNavigate();
  // The tab shown, kept in the URL (`?tab=rooms`), so that the room details can return to it.
  const [params, setParams] = useSearchParams();
  const tab = params.get("tab") === "rooms" ? "rooms" : "doorways";
  const rooms = useRooms();
  const doorways = useDoorways();
  const error = rooms.error ?? doorways.error;

  const addDoorway = (
    <Tooltip title={rooms.data?.length === 0 && "Add a room first"}>
      <Button
        size="small"
        icon={<PlusOutlined />}
        disabled={!rooms.data?.length}
        title={rooms.data?.length ? "Add a doorway" : undefined}
        aria-label="Add a doorway"
        onClick={() => navigate("/admin/doorways/new")}
      />
    </Tooltip>
  );
  const addRoom = (
    <Button
      size="small"
      icon={<PlusOutlined />}
      title="Add a room"
      aria-label="Add a room"
      onClick={() => navigate("/admin/rooms/new")}
    />
  );

  return (
    <Row gutter={[12, 12]}>
      {error && (
        <Col span={24}>
          <Alert type="error" title={error.message} />
        </Col>
      )}
      <Col span={24}>
        <Card
          size="small"
          title={
            <BackTitle to="/" label="Back to monitoring">
              Configuration
            </BackTitle>
          }
        >
          <Tabs
            size="small"
            activeKey={tab}
            onChange={(key) => setParams(key === "rooms" ? { tab: key } : {})}
            tabBarExtraContent={tab === "rooms" ? addRoom : addDoorway}
            items={[
              {
                key: "doorways",
                label: "Doorways",
                children: <DoorwayTable />,
              },
              { key: "rooms", label: "Rooms", children: <RoomTable /> },
            ]}
          />
        </Card>
      </Col>
    </Row>
  );
}
