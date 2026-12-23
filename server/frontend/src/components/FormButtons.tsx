// SPDX-License-Identifier: MPL-2.0
import { Button, Flex, Popconfirm, Tooltip } from "antd";
import { useNavigate } from "react-router";

/** The deletion that a form offers. */
interface Deletion {
  question: string;
  /** Why it is not possible, if so. */
  blocked?: string;
  pending: boolean;
  onConfirm: () => void;
}

/**
 * The buttons below a form of the configuration: Save, which submits it, Cancel, which goes to
 * `returnTo`, and Delete for something that exists.
 */
export default function FormButtons(props: {
  saving: boolean;
  returnTo: string;
  deletion?: Deletion;
}) {
  const navigate = useNavigate();
  const { deletion } = props;
  const disabled = deletion?.blocked !== undefined;
  return (
    <Flex gap="small" justify="space-between">
      <Flex gap="small">
        <Button type="primary" htmlType="submit" loading={props.saving}>
          Save
        </Button>
        <Button onClick={() => navigate(props.returnTo)}>Cancel</Button>
      </Flex>
      {deletion && (
        <Tooltip title={deletion.blocked}>
          <Popconfirm
            title={deletion.question}
            disabled={disabled}
            onConfirm={deletion.onConfirm}
          >
            <Button danger disabled={disabled} loading={deletion.pending}>
              Delete
            </Button>
          </Popconfirm>
        </Tooltip>
      )}
    </Flex>
  );
}
