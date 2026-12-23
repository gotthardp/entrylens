// SPDX-License-Identifier: MPL-2.0
import { useEffect } from "react";
import { Card, Col, Form, Input, InputNumber, Row } from "antd";
import type { Room } from "../api/client";
import { useDeleteRoom, useSaveRoom } from "../api/queries";
import BackTitle from "./BackTitle";
import FormButtons from "./FormButtons";

/** An empty threshold is none. */
type Fields = { name: string; threshold?: number | null };

/**
 * Edits `room`, or creates one without it; then goes to `returnTo`. A room `used` by a doorway
 * cannot be deleted.
 */
export default function RoomForm(props: {
  room: Room | undefined;
  used: boolean;
  returnTo: string;
}) {
  const { room, used, returnTo } = props;
  const [form] = Form.useForm<Fields>();
  useEffect(() => {
    if (room)
      form.setFieldsValue({ name: room.name, threshold: room.threshold });
  }, [room, form]);

  const save = useSaveRoom(room?.id, returnTo);
  const remove = useDeleteRoom(returnTo);

  return (
    <Card
      size="small"
      title={
        <BackTitle to={returnTo} label="Back to configuration">
          {room ? `Room ${room.name}` : "New room"}
        </BackTitle>
      }
    >
      <Form
        form={form}
        layout="vertical"
        onFinish={({ name, threshold }: Fields) =>
          save.mutate({ name, threshold: threshold ?? null })
        }
      >
        <Row gutter={12}>
          <Col xs={24} sm={12}>
            <Form.Item
              name="name"
              label="Name"
              rules={[{ required: true, whitespace: true, max: 100 }]}
            >
              <Input autoFocus />
            </Form.Item>
          </Col>
          <Col xs={24} sm={12}>
            <Form.Item
              name="threshold"
              label="Occupancy threshold"
              extra="Crowded above it; empty for none."
            >
              <InputNumber min={1} precision={0} style={{ width: "100%" }} />
            </Form.Item>
          </Col>
        </Row>
        <FormButtons
          saving={save.isPending}
          returnTo={returnTo}
          deletion={
            room && {
              question: `Delete room ${room.name}?`,
              blocked: used
                ? "A doorway uses this room, so it cannot be deleted."
                : undefined,
              pending: remove.isPending,
              onConfirm: () => remove.mutate(room.id),
            }
          }
        />
      </Form>
    </Card>
  );
}
