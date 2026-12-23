// SPDX-License-Identifier: MPL-2.0
import { Alert, Button, Card, Flex, Form, Input } from "antd";
import { useLogin, type LoginInput } from "../api/queries";
import { siteTitle } from "../site";

/** The login page, shown instead of any page without a session. */
export default function Login() {
  const login = useLogin();
  return (
    <Flex justify="center" style={{ paddingTop: "15vh" }}>
      <Card size="small" title={siteTitle} style={{ width: 320 }}>
        <Form
          layout="vertical"
          requiredMark={false}
          onFinish={(fields: LoginInput) => login.mutate(fields)}
        >
          {login.error && (
            <Form.Item>
              <Alert type="error" title={login.error.message} />
            </Form.Item>
          )}
          <Form.Item name="name" label="Name" rules={[{ required: true }]}>
            <Input autoFocus autoComplete="username" />
          </Form.Item>
          <Form.Item
            name="password"
            label="Password"
            rules={[{ required: true }]}
          >
            <Input.Password autoComplete="current-password" />
          </Form.Item>
          <Button
            type="primary"
            htmlType="submit"
            block
            loading={login.isPending}
          >
            Log in
          </Button>
        </Form>
      </Card>
    </Flex>
  );
}
