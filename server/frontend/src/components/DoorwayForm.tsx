// SPDX-License-Identifier: MPL-2.0
import { useEffect } from "react";
import { Card, Col, Form, Input, Row, Select } from "antd";
import type { Doorway, Room } from "../api/client";
import { useDeleteDoorway, useSaveDoorway } from "../api/queries";
import BackTitle from "./BackTitle";
import FormButtons from "./FormButtons";

interface Fields {
  dev_eui?: string;
  inside_room: number;
  outside_room?: number;
  note?: string;
}

/** A value of the sensor's last session, read-only; none before its first report. */
function Value(props: { value?: string | number | null }) {
  return (
    <Input
      readOnly
      variant="filled"
      value={props.value ?? ""}
      placeholder="None yet"
    />
  );
}

/** What the sensor of `doorway` last reported; empty after a change of the DevEUI. */
function SensorSession(props: { doorway: Doorway }) {
  const { doorway } = props;
  return (
    <>
      <Form.Item label="DevAddr" extra="Assigned when the sensor joined.">
        <Value value={doorway.dev_addr} />
      </Form.Item>
      <Form.Item label="Total passages outside → inside">
        <Value value={doorway.inbound_total} />
      </Form.Item>
      <Form.Item label="Total passages inside → outside">
        <Value value={doorway.outbound_total} />
      </Form.Item>
      <Form.Item label="Last frame number">
        <Value value={doorway.f_cnt} />
      </Form.Item>
      <Form.Item label="Firmware">
        <Value value={doorway.firmware} />
      </Form.Item>
    </>
  );
}

/** Edits `doorway`, or creates one without it, between two of `rooms`; then goes to `returnTo`. */
export default function DoorwayForm(props: {
  doorway: Doorway | undefined;
  rooms: Room[];
  returnTo: string;
}) {
  const { doorway, rooms, returnTo } = props;
  const [form] = Form.useForm<Fields>();
  // The form is filled with the saved values, and again only when they change: not at every
  // sensor report, which would discard an edit in progress.
  const [devEui, inside, outside, note] = [
    doorway?.dev_eui,
    doorway?.inside_room,
    doorway?.outside_room,
    doorway?.note,
  ];
  useEffect(() => {
    if (inside !== undefined) {
      form.setFieldsValue({
        dev_eui: devEui ?? "",
        inside_room: inside,
        outside_room: outside ?? undefined,
        note: note ?? "",
      });
    }
  }, [devEui, inside, outside, note, form]);
  const roomOptions = rooms.map((r) => ({ value: r.id, label: r.name }));

  const save = useSaveDoorway(doorway?.id, returnTo);
  const remove = useDeleteDoorway(returnTo);

  // The passages and the occupancy counted through a doorway belong to its rooms.
  const fixed = doorway?.has_passages;

  return (
    <Card
      size="small"
      title={
        <BackTitle to={returnTo} label="Back to configuration">
          {doorway ? "Doorway" : "New doorway"}
        </BackTitle>
      }
    >
      <Form
        form={form}
        layout="vertical"
        onFinish={(fields: Fields) =>
          save.mutate({
            dev_eui: fields.dev_eui ?? null,
            inside_room: fields.inside_room,
            outside_room: fields.outside_room ?? null,
            note: fields.note ?? null,
          })
        }
      >
        {fixed && (
          <Form.Item>
            Passages were counted through this doorway, so its rooms cannot be
            changed.
          </Form.Item>
        )}
        <Row gutter={12}>
          <Col xs={24} sm={12}>
            <Form.Item
              name="dev_eui"
              label="Sensor DevEUI"
              extra="16 hex digits; empty without a sensor."
              rules={[
                {
                  validator: (_, value?: string) =>
                    !value ||
                    /^[0-9a-f]{16}$/i.test(value.replace(/[\s:-]/g, ""))
                      ? Promise.resolve()
                      : Promise.reject(
                          new Error(
                            "The DevEUI must have 16 hexadecimal digits",
                          ),
                        ),
                },
              ]}
            >
              <Input placeholder="e.g. AC1F09FFFE0A0001" />
            </Form.Item>
            <Form.Item
              name="inside_room"
              label="Inside room"
              extra="The room the sensor is mounted in."
              rules={[{ required: true }]}
            >
              <Select options={roomOptions} disabled={fixed} />
            </Form.Item>
            <Form.Item
              name="outside_room"
              label="Outside room"
              extra="Empty for the outside corridor."
              dependencies={["inside_room"]}
              rules={[
                ({ getFieldValue }) => ({
                  validator: (_, value) =>
                    value !== undefined &&
                    value === getFieldValue("inside_room")
                      ? Promise.reject(
                          new Error("Inside and outside room must differ"),
                        )
                      : Promise.resolve(),
                }),
              ]}
            >
              <Select options={roomOptions} allowClear disabled={fixed} />
            </Form.Item>
            <Form.Item
              name="note"
              label="Note"
              extra="Tells apart doorways between the same rooms."
            >
              <Input maxLength={50} placeholder="e.g. north door" />
            </Form.Item>
          </Col>
          {doorway && (
            <Col xs={24} sm={12}>
              <SensorSession doorway={doorway} />
            </Col>
          )}
        </Row>
        <FormButtons
          saving={save.isPending}
          returnTo={returnTo}
          deletion={
            doorway && {
              question: "Delete this doorway?",
              blocked: doorway.has_passages
                ? "Passages were counted through this doorway, so it cannot be deleted."
                : undefined,
              pending: remove.isPending,
              onConfirm: () => remove.mutate(doorway.id),
            }
          }
        />
      </Form>
    </Card>
  );
}
