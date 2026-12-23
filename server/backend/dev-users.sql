-- SPDX-License-Identifier: MPL-2.0
--
-- Development users, with their names as passwords: admin (an administrator) and viewer. Only for
-- development databases: `make demo` adds them. Not packaged, and the server refuses to start with
-- them when its cookies are secure, i.e. outside development.
--
--   sqlite3 entrylens.db < dev-users.sql

INSERT INTO users (name, password, role) VALUES
    ('admin', '$argon2id$v=19$m=19456,t=2,p=1$BfsSqgFlrJA5jB46aSxmPQ$SevfMD08KSIF7cMSwSqXNpxrI3wcGcZOhOm/1m3XA5Q', 'admin'),
    ('viewer', '$argon2id$v=19$m=19456,t=2,p=1$yW4UQaWlSzO+dpjyPi9FmQ$P9F2VmVfj62EiJc0E9Dm8Z3nDB9CJKL2+JB9SjeRdKk', 'viewer')
ON CONFLICT (name) DO NOTHING;
