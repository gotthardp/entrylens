// SPDX-License-Identifier: MPL-2.0
import { Button, Card, Flex, Statistic, theme } from "antd";
import { BellFilled, LogoutOutlined, SettingOutlined } from "@ant-design/icons";
import { Link, useNavigate } from "react-router";
import { useAdmin, useLogout, useOccupancy, useSession } from "../api/queries";
import { TOTAL_COLOR } from "../occupancyChart";
import { siteTitle } from "../site";
import { counted } from "../text";
import Toggle from "./Toggle";

/**
 * The card with the site's name, the buttons to the configuration and to log out, the total
 * occupancy, which shows or hides its line in the chart, and the alarm bell.
 */
export default function OccupancySummary(props: {
  totalShown: boolean;
  onToggleTotal: () => void;
}) {
  const { totalShown, onToggleTotal } = props;
  const { token } = theme.useToken();
  const navigate = useNavigate();
  const { data, isPending } = useOccupancy();
  const session = useSession();
  const admin = useAdmin();
  const logout = useLogout();

  const failed = data?.failed_sensors ?? 0;
  const crowded = data?.crowded_rooms ?? 0;
  // One alarm bell for both; what it warns about when hovered.
  const warnings = [
    failed > 0 && counted(failed, "failed sensor"),
    crowded > 0 && counted(crowded, "crowded room"),
  ]
    .filter(Boolean)
    .join(", ");
  const alarmBell = (
    <BellFilled
      title={warnings}
      aria-label={warnings}
      style={{ fontSize: token.fontSizeHeading1, color: token.colorError }}
    />
  );
  // The fewest and the most entries into a room today, e.g. "92 – 167": a summary of the table,
  // not the visitors, whom re-entries make unknown.
  const entries = data?.rooms.map((r) => r.entries) ?? [];
  const [fewest, most] = [Math.min(...entries), Math.max(...entries)];
  const entriesRange = fewest === most ? `${most}` : `${fewest} – ${most}`;

  return (
    <Card
      size="small"
      style={{ height: "100%" }}
      title={siteTitle}
      extra={
        <Flex>
          {admin && (
            <Button
              type="text"
              icon={<SettingOutlined />}
              title="Configuration"
              aria-label="Configuration"
              onClick={() => navigate("/admin")}
            />
          )}
          <Button
            type="text"
            icon={<LogoutOutlined />}
            title={`Log out ${session.data?.name ?? ""}`}
            aria-label="Log out"
            loading={logout.isPending}
            onClick={() => logout.mutate()}
          />
        </Flex>
      }
    >
      <Flex gap={24} align="flex-end">
        <Statistic
          title="Total occupancy"
          value={data?.total ?? 0}
          loading={isPending}
          formatter={(value) => (
            <Toggle
              large
              value={Number(value)}
              color={TOTAL_COLOR}
              shown={totalShown}
              onToggle={onToggleTotal}
            />
          )}
        />
        {entries.length > 0 && (
          <Statistic
            title="Room entries today"
            value={entriesRange}
            formatter={() => (
              <span title="The fewest and the most entries into a room since midnight">
                {entriesRange}
              </span>
            )}
          />
        )}
        {/* At the right edge; administrators go on to the doorways of the failed
            sensors. */}
        {warnings && (
          <span style={{ marginLeft: "auto" }}>
            {failed > 0 && admin ? (
              <Link to="/admin">{alarmBell}</Link>
            ) : (
              alarmBell
            )}
          </span>
        )}
      </Flex>
    </Card>
  );
}
