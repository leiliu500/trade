"""Create/update a dedicated read-only dashboard role without printing secrets."""
import os
from pathlib import Path
import secrets
import subprocess

root = Path(__file__).resolve().parent.parent
env = root / '.env'
lines = env.read_text().splitlines()
password = next((line.split('=', 1)[1].strip() for line in lines if line.startswith('DASHBOARD_DB_PASSWORD=')), None)
if not password:
    password = secrets.token_urlsafe(32)
    with env.open('a') as out:
        out.write('\nDASHBOARD_DB_PASSWORD='+password+'\n')
    os.chmod(env, 0o600)
escaped = password.replace("'", "''")
sql = """DO $$ BEGIN
IF NOT EXISTS (SELECT FROM pg_roles WHERE rolname='perplab_dashboard') THEN
  CREATE ROLE perplab_dashboard LOGIN;
END IF;
END $$;
ALTER ROLE perplab_dashboard PASSWORD '%s';
ALTER ROLE perplab_dashboard SET default_transaction_read_only=on;
GRANT CONNECT ON DATABASE perplab TO perplab_dashboard;
GRANT USAGE ON SCHEMA public TO perplab_dashboard;
GRANT SELECT ON identity,account,fills,decisions,runtime TO perplab_dashboard;
""" % escaped
result = subprocess.run(['docker-compose', 'exec', '-T', 'postgres', 'psql', '-U', 'perplab', '-d', 'perplab', '-v', 'ON_ERROR_STOP=1'],
                        input=sql, text=True, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
if result.returncode:
    raise SystemExit('Dashboard role provisioning failed. Ensure the updated engine has initialized its runtime table.')
print('Dashboard read-only database role configured.')
