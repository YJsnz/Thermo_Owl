# SQLite schema migrations

迁移按三位数字版本升序执行并记录在 `schema_migrations`。遥测库与标定库分离；修改遥测表时新增迁移，不改写已应用迁移。
