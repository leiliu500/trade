"""Provision separate dashboard and bounded supervisor roles without printing secrets."""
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
GRANT SELECT ON identity,account,fills,decisions,runtime,policy_versions,policy_control,policy_applications,supervisor_reviews,supervisor_memory,supervisor_state TO perplab_dashboard;
GRANT SELECT ON opportunity_observations,ai_request_audit,schedule_experiments,schedule_lanes,schedule_fills TO perplab_dashboard;
""" % escaped
supervisor_password = next((line.split('=', 1)[1].strip() for line in lines if line.startswith('SUPERVISOR_DB_PASSWORD=')), None)
if not supervisor_password:
    supervisor_password = secrets.token_urlsafe(32)
    with env.open('a') as out:
        out.write('\nSUPERVISOR_DB_PASSWORD='+supervisor_password+'\n')
    os.chmod(env, 0o600)
sql += """DO $$ BEGIN
IF NOT EXISTS (SELECT FROM pg_roles WHERE rolname='perplab_supervisor') THEN
  CREATE ROLE perplab_supervisor LOGIN;
END IF;
END $$;
ALTER ROLE perplab_supervisor PASSWORD '%s';
GRANT CONNECT ON DATABASE perplab TO perplab_supervisor;
GRANT USAGE ON SCHEMA public TO perplab_supervisor;
GRANT SELECT ON identity,account,fills,decisions,runtime,policy_versions,policy_control,policy_applications,supervisor_reviews,supervisor_memory,supervisor_state TO perplab_supervisor;
GRANT SELECT ON opportunity_observations,ai_request_audit,schedule_experiments,schedule_lanes,schedule_fills TO perplab_supervisor;
GRANT INSERT ON policy_versions,supervisor_reviews,supervisor_memory,supervisor_state TO perplab_supervisor;
GRANT UPDATE(status) ON policy_versions TO perplab_supervisor;
GRANT UPDATE(version,updated_at) ON policy_control TO perplab_supervisor;
GRANT UPDATE(status,policy_version,evaluation) ON supervisor_reviews TO perplab_supervisor;
GRANT UPDATE(payload,updated_at) ON supervisor_state TO perplab_supervisor;
GRANT USAGE,SELECT ON SEQUENCE policy_versions_id_seq,supervisor_reviews_id_seq,supervisor_memory_id_seq TO perplab_supervisor;
""" % supervisor_password.replace("'", "''")
experiment_password = next((line.split('=', 1)[1].strip() for line in lines if line.startswith('EXPERIMENT_DB_PASSWORD=')), None)
if not experiment_password:
    experiment_password=secrets.token_urlsafe(32)
    with env.open('a') as out:out.write('\nEXPERIMENT_DB_PASSWORD='+experiment_password+'\n')
    os.chmod(env,0o600)
sql += """DO $$ BEGIN
IF NOT EXISTS (SELECT FROM pg_roles WHERE rolname='perplab_experiment') THEN
  CREATE ROLE perplab_experiment LOGIN;
END IF;
END $$;
ALTER ROLE perplab_experiment PASSWORD '%s';
GRANT CONNECT ON DATABASE perplab TO perplab_experiment;
GRANT USAGE ON SCHEMA public TO perplab_experiment;
GRANT SELECT ON runtime,identity,policy_versions TO perplab_experiment;
GRANT SELECT,INSERT ON opportunity_observations,ai_request_audit,schedule_experiments,schedule_lanes,schedule_fills TO perplab_experiment;
GRANT UPDATE ON schedule_experiments,schedule_lanes TO perplab_experiment;
GRANT USAGE,SELECT ON SEQUENCE opportunity_observations_id_seq,schedule_experiments_id_seq,schedule_fills_id_seq TO perplab_experiment;
""" % experiment_password.replace("'", "''")
result = subprocess.run(['docker-compose', 'exec', '-T', 'postgres', 'psql', '-U', 'perplab', '-d', 'perplab', '-v', 'ON_ERROR_STOP=1'],
                        input=sql, text=True, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
if result.returncode:
    raise SystemExit('Role provisioning failed. Ensure the updated engine has initialized all policy tables.')
print('Dashboard, supervisor, and isolated experiment database roles configured.')
