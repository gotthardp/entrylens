// SPDX-License-Identifier: MPL-2.0
import { useMemo, type UIEvent } from "react";
import { Alert, Card, Spin, Table, type TableProps } from "antd";
import type {
  InfiniteData,
  UseInfiniteQueryResult,
} from "@tanstack/react-query";

/** Height of the table's scrolled rows, in pixels. */
const HEIGHT = 500;

/**
 * A card with a table of raw data, newest first, whose rows scroll: nearing their end loads the
 * next page of `query`. Only the visible rows are rendered, so any number of pages can be loaded.
 */
export default function RawTable<T extends Record<string, unknown>>(props: {
  title: string;
  query: UseInfiniteQueryResult<InfiniteData<T[]>>;
  rowKey: keyof T & string;
  columns: TableProps<T>["columns"];
}) {
  const { title, query, rowKey, columns } = props;
  const rows = useMemo(() => query.data?.pages.flat(), [query.data]);
  const onScroll = (e: UIEvent<HTMLDivElement>) => {
    const { scrollTop, scrollHeight, clientHeight } = e.currentTarget;
    // Within half the height of the end.
    if (
      scrollHeight - scrollTop - clientHeight < HEIGHT / 2 &&
      query.hasNextPage &&
      !query.isFetchingNextPage
    )
      query.fetchNextPage();
  };

  const error = query.error && (
    <Alert type="error" title={query.error.message} />
  );
  // A reload that fails keeps the rows already loaded.
  if (!rows && error) return error;
  return (
    <Card
      size="small"
      title={title}
      extra={query.isFetchingNextPage && <Spin size="small" />}
    >
      {error}
      <Table
        size="small"
        virtual
        rowKey={rowKey}
        loading={query.isPending}
        dataSource={rows}
        columns={columns}
        pagination={false}
        scroll={{ y: HEIGHT }}
        onScroll={onScroll}
      />
    </Card>
  );
}
