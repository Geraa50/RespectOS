"""Run from project root: python3 tools/kaminet.py [--refresh] [task1 task2 task3]."""
import concurrent.futures as cf
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import requests

config = Path('opencode.json')
cfg = json.loads(config.read_text())
provider = cfg['provider']['kaminet']
opts = provider['options']
key = opts['apiKey']
assert key.startswith('{file:') and opts['baseURL'].rstrip('/') == 'https://ai.kaminet.xyz/kaminet/v1'
headers = {'Authorization': 'Bearer ' + Path(key[6:-1]).expanduser().read_text().strip()}
cache = Path('build/kaminet.json')
pool = ['gpt-6.3-astra', 'gpt-6.2-astra', 'claude-fable-5.2', 'claude-opus-5', 'claude-sonnet-5', 'gpt-6.2-sol',
        'grok-4.7', 'gpt-6-astra', 'gpt-6-sol', 'gpt-6.1-terra']


def api(path, body=None):
    r = requests.request('GET' if body is None else 'POST', opts['baseURL'].rstrip('/') + path,
                         headers=headers, json=body, timeout=60, allow_redirects=False)
    r.raise_for_status()
    return r.json()


def catalog():
    return [m['id'] for m in api('/models')['data']]


def probe(model):
    start = time.monotonic()
    result = {'model': model, 'stage': 'tool'}
    messages = [dict(role='user', content='Call limits once. Then return only a C boolean expression checking [off,off+n) fits a buffer of size cap. All size_t. Avoid overflow. Use the variable names returned by limits.')]
    tool = dict(type='function', function=dict(name='limits', parameters=dict(type='object', properties={})))
    body = dict(model=model, messages=messages, tools=[tool], max_tokens=512)
    try:
        msg = api('/chat/completions', body)['choices'][0]['message']
        call, = msg['tool_calls']
        if call['function']['name'] != 'limits' or json.loads(call['function']['arguments']) != {}:
            raise ValueError()
        result['stage'] = 'followup'
        messages.extend([msg, dict(role='tool', tool_call_id=call['id'], content='off=i, n=len, cap=size')])
        answer = api('/chat/completions', body)['choices'][0]['message']['content']
        result['stage'] = 'expression'
        expr = re.sub(r'\s+', '', answer).strip('`;').removeprefix('c').strip('`;')
        result['answer'] = answer[:180]
        if re.fullmatch(r'\(?\(?i<=size\)?&&\(?len<=\(?size-i\)?\)?\)?', expr) and expr.count('(')==expr.count(')') or expr in ('len<=size&&i<=size-len','(len<=size)&&(i<=size-len)'):
            result['stage'] = 'pass'
    except Exception as e:
        result['error'] = getattr(getattr(e, 'response', None), 'status_code', type(e).__name__)
    result['seconds'] = round(time.monotonic()-start, 2)
    print(result, flush=True)
    return result


def save(data):
    cache.parent.mkdir(exist_ok=True)
    cache.write_text(json.dumps(data, indent=2))


def rank(data):
    # Prefer the requested flagship shortlist, then latency among passing peers.
    return [r['model'] for r in sorted(data['tests'], key=lambda r: (r['model'] not in pool[:4], r['seconds']))
            if r['stage'] == 'pass' and r['model'] in data['ids'] and r['model'] not in data['failed']]


def configure(routes):
    for model in routes:
        provider['models'].setdefault(model, dict(name=model, tool_call=True))
    for i in range(3):
        cfg['agent'][f'developer-{i+1}']['model'] = 'kaminet/' + routes[i % len(routes)]
    old = config.read_bytes()
    if json.loads(old) != cfg:
        with (cache.parent / f'opencode-{time.time_ns()}.bak').open('xb') as f:
            os.fchmod(f.fileno(), 0o600)
            f.write(old)
        tmp = config.with_suffix('.json.tmp')
        with tmp.open('x') as f:
            os.fchmod(f.fileno(), 0o600)
            json.dump(cfg, f, ensure_ascii=False, indent=2)
        tmp.replace(config)


def run(job):
    i, prompt, model = job
    agent = f'developer-{i+1}'
    env = dict(os.environ, OPENCODE_CONFIG_CONTENT=json.dumps({'agent': {agent: {'mode':'all', 'model':'kaminet/'+model}}}))
    print('start', agent, model, time.time(), flush=True)
    try:
        proc = subprocess.run(['opencode','run','--format','json','--agent',agent,'-m','kaminet/'+model,'--',prompt],
                              env=env, capture_output=True, text=True, timeout=480)
    except subprocess.TimeoutExpired as e:
        return False, b'tool_use' in (e.stdout or b'')
    events = [json.loads(s) for s in proc.stdout.splitlines() if s.startswith('{')]
    text = [e['part']['text'] for e in events if e['type']=='text']
    tools = [e['part']['tool'] for e in events if e['type']=='tool_use']
    ok = not proc.returncode and text and events[-1]['type']=='step_finish' and not any(e['type']=='error' for e in events)
    print('end',agent,model,time.time(),tools, text[-1][:1200] if ok else 'failed', flush=True)
    return bool(ok), bool(tools)


if __name__ == '__main__':
    args = sys.argv[1:]
    refresh = '--refresh' in args
    tasks = [s for s in args if s != '--refresh']
    if len(tasks)>3:
        sys.exit(__doc__)
    with cf.ThreadPoolExecutor(3) as executor:
        data = json.loads(cache.read_text()) if cache.exists() else {}
        if refresh or time.time()-data.get('time',0)>1800:
            ids = catalog()
            tests = list(executor.map(probe, [m for m in pool if m in ids]))
            data = dict(time=time.time(), ids=catalog() if any('error' in r for r in tests) else ids, tests=tests, failed=[])
            save(data)
        pending = list(enumerate(tasks))
        while True:
            routes = rank(data)
            print('routes', routes, flush=True)
            if not routes:
                sys.exit('No verified route')
            configure(routes)
            if not pending:
                break
            jobs = [(i,p,routes[i%len(routes)]) for i,p in pending]
            pending = []
            for (i,p,m),(ok,used) in zip(jobs,executor.map(run,jobs)):
                if not ok:
                    data['ids'] = catalog()
                    data['failed'].append(m)
                    save(data)
                    if used:
                        if rank(data):
                            configure(rank(data))
                        sys.exit('Review partial work before retry')
                    pending.append((i,p))
