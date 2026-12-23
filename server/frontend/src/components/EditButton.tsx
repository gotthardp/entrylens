// SPDX-License-Identifier: MPL-2.0
import { Button } from "antd";
import { EditOutlined } from "@ant-design/icons";
import { useNavigate } from "react-router";

/** The button of a table row that goes to the page `to`, where its item is edited. */
export default function EditButton(props: { to: string }) {
  const navigate = useNavigate();
  return (
    <Button
      size="small"
      icon={<EditOutlined />}
      title="Edit"
      aria-label="Edit"
      onClick={() => navigate(props.to)}
    />
  );
}
