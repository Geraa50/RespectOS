"""Host only: python3 tools/kaminet.py [--refresh] [--complex] [task1 task2 task3]."""
import concurrent.futures as cf
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import tempfile
import requests
from watch import watch

config = Path('opencode.json')
if __name__ == '__main__':
    cfg = json.loads(config.read_text())
    provider = cfg['provider']['kaminet']
    opts = provider['options']
    key = opts['apiKey']
    if not key.startswith('{file:') or opts['baseURL'].rstrip('/') != 'https://ai.kaminet.xyz/kaminet/v1':
        sys.exit('Unexpected provider configuration')
    headers = {'Authorization': 'Bearer ' + Path(key[6:-1]).expanduser().read_text().strip()}
cache = Path('build/kaminet.json')
pool = ['gpt-6.3-astra', 'gpt-6.2-astra', 'claude-fable-5.2', 'claude-opus-5', 'claude-sonnet-5', 'gpt-6.2-sol',
        'grok-4.7', 'gpt-6-astra', 'gpt-6-sol', 'gpt-6.1-terra']


def api(path, body=None, timeout=None):
    r = requests.request('GET' if body is None else 'POST', opts['baseURL'].rstrip('/') + path,
                         headers=headers, json=body, timeout=(5, timeout or (60 if body else 25)), allow_redirects=False)
    r.raise_for_status()
    return r.json()


def catalog(previous=None):
    try:
        return [m['id'] for m in api('/models')['data']]
    except (requests.RequestException, ValueError, KeyError, TypeError) as e:
        print('catalog unavailable:', type(e).__name__, flush=True)
        if previous is None:
            sys.exit('No current catalog')
        return previous


def probe(model):
    start = time.monotonic()
    result = {'model': model, 'stage': 'tool'}
    def completion():
        response = api('/chat/completions', body)
        usage = response.get('usage') or {}
        for field in ('prompt_tokens', 'completion_tokens'):
            n = usage.get(field)
            result.setdefault(field, []).append(n if type(n) is int and n >= 0 else None)
        choice = response['choices'][0]
        result.setdefault('finish', []).append(choice.get('finish_reason'))
        if choice.get('finish_reason') == 'length':
            raise ValueError('truncated')
        return choice['message']
    messages = [dict(role='user', content='Call limits once. Then return only a C boolean expression checking [off,off+n) fits a buffer of size cap. All size_t. Avoid overflow. Use the variable names returned by limits.')]
    tool = dict(type='function', function=dict(name='limits', parameters=dict(type='object', properties={})))
    body = dict(model=model, messages=messages, tools=[tool], max_tokens=512)
    try:
        msg = completion()
        call, = msg['tool_calls']
        if call['function']['name'] != 'limits' or json.loads(call['function']['arguments']) != {}:
            raise ValueError()
        result['stage'] = 'followup'
        messages.extend([msg, dict(role='tool', tool_call_id=call['id'], content='off=i, n=len, cap=size')])
        answer = completion()['content']
        result['stage'] = 'expression'
        expr = re.sub(r'\s+', '', answer).strip('`;').removeprefix('c').strip('`;')
        if re.fullmatch(r'\(?\(?i<=size\)?&&\(?len<=\(?size-i\)?\)?\)?', expr) and expr.count('(')==expr.count(')') or expr in ('len<=size&&i<=size-len','(len<=size)&&(i<=size-len)'):
            result['stage'] = 'pass'
    except Exception as e:
        result['error'] = getattr(getattr(e, 'response', None), 'status_code', type(e).__name__)
    elapsed = time.monotonic()-start
    result['seconds'] = round(elapsed, 2)
    counts = result.get('completion_tokens', [])
    if len(counts) == 2 and None not in counts:
        result['output_tokens'] = sum(counts)
        result['end_to_end_tps'] = round(sum(counts)/elapsed, 2)
    print(result, flush=True)
    return result


def ping(model):
    start = time.monotonic()
    row = dict(model=model)
    try:
        body = dict(model=model, messages=[dict(role='user', content='Reply with exactly OK')],
                    max_tokens=128, stream=False)
        reply = api('/chat/completions', body, timeout=30)
        choice = reply['choices'][0]
        text = (choice['message'].get('content') or '').strip()
        row['status'] = 'ok' if text == 'OK' else ('other' if text else 'empty')
        row['truncated'] = choice.get('finish_reason') == 'length'
        n = (reply.get('usage') or {}).get('completion_tokens')
        row['output_tokens'] = n if type(n) is int else None
    except (requests.RequestException, ValueError, KeyError, TypeError, IndexError, AttributeError) as exc:
        row['status'] = str(getattr(getattr(exc,'response',None),'status_code',type(exc).__name__))
    row['seconds'] = round(time.monotonic()-start, 3)
    return row


def benchmark():
    previous = cache.with_name('kaminet-catalog.json')
    snapshot = json.loads(previous.read_text()) if previous.exists() else {}
    ids = snapshot['ids'] if 0 <= time.time()-snapshot.get('time',0)<120 else catalog()
    report = dict(start=time.time(), ids=ids, results=[], tests=[])
    cache.parent.mkdir(exist_ok=True)
    target = cache.with_name(f'kaminet-bench-{int(report["start"])}.json')
    print(target, len(ids), flush=True)

    def record(key, row):
        report[key].append(row)
        target.write_text(json.dumps(report,indent=2))
        if key == 'results':
            print(row, flush=True)

    with cf.ThreadPoolExecutor(3) as executor:
        pending = [executor.submit(ping,m) for m in dict.fromkeys(ids)]
        for job in cf.as_completed(pending):
            record('results', job.result())
        current = catalog([])
        report['updated_ids'] = current
        for job in cf.as_completed([executor.submit(ping,m) for m in sorted(set(current)-set(ids))]):
            record('results', job.result())
        passed = [r for r in sorted(report['results'],key=lambda r:r['seconds'])
                  if r['status']=='ok' and not r['truncated'] and r['model'] in (current or ids)]
        for job in cf.as_completed([executor.submit(probe,r['model']) for r in passed[:6]]):
            record('tests', job.result())
    report['end'] = time.time()
    target.write_text(json.dumps(report,indent=2))


def save(data):
    cache.parent.mkdir(exist_ok=True)
    cache.write_text(json.dumps(data, indent=2))


def rank(data):
    # Prefer the requested flagship shortlist, then latency among passing peers.
    return [r['model'] for r in sorted(data['tests'], key=lambda r: (r['model'] not in pool[:4], r['seconds'], -r.get('end_to_end_tps',0)))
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
    permissions = {'task':'deny', 'bash':{'*':'deny','git diff*':'allow','git status*':'allow',
                   'git ls-files*':'allow','make -s -f tests/storage_vm.mk test-storage-vm':'allow'}}
    env = dict(os.environ, OPENCODE_CONFIG_CONTENT=json.dumps({'agent': {agent: {'mode':'all', 'model':'kaminet/'+model, 'permission':permissions}}}))
    print('start', agent, model, time.time(), flush=True)
    usage = {}
    start = time.monotonic()
    try:
        reason = watch(['opencode','run','--format','json','--agent',agent,'-m','kaminet/'+model,'--',
                      'Host only. No hardware, serial, flashing, secrets, commits, delegation or network. '+prompt],
                     env, (90,90,None) if '--complex' in sys.argv else (30,90,180), usage)
    except (OSError, ValueError, TypeError, AttributeError) as e:
        reason = type(e).__name__
    return reason, dict(model=model, seconds=round(time.monotonic()-start,2), tokens=usage, status=reason)


def dispatch(executor, data, tasks):
    active = {}
    blocked = False

    def submit(i, retry=False):
        nonlocal blocked
        routes = rank(data)
        if not routes:
            blocked = True
            print('No verified alternative', i, flush=True)
            return
        model = min(routes, key=lambda m: sum(x[1]==m for x in active.values()))
        prompt = tasks[i]
        if retry:
            diff = subprocess.check_output(['git','diff','HEAD','--name-only','-z'], timeout=5)
            new = subprocess.check_output(['git','ls-files','--others','--exclude-standard','-z'], timeout=5)
            paths = [os.fsdecode(p) for p in (diff+new).split(b'\0') if p and os.fsdecode(p) in prompt]
            prompt = (f'Interrupted job. Known matching modified or new paths: {paths!r}. '
                      'First inspect git diff HEAD and untracked files for your assigned paths. Preserve partial work; '
                      'only finish missing steps and verify. '+prompt)
        active[executor.submit(run,(i,prompt,model))] = i,model

    for i in range(len(tasks)):
        submit(i)
    while active:
        future = next(cf.as_completed(active))
        i, model = active.pop(future)
        reason, stats = future.result()
        data['runs'] = (data.get('runs', []) + [stats])[-100:]
        save(data)
        print('end', i, stats, flush=True)
        if reason != 'ok':
            data['failed'].append(model)
            save(data)
            data['ids'] = catalog(data['ids'])
            save(data)
            submit(i, True)
    if blocked:
        sys.exit('Incomplete jobs')


if __name__ == '__main__':
    args = sys.argv[1:]
    if '--background' in args:
        cache.parent.mkdir(exist_ok=True)
        args.remove('--background')
        with tempfile.NamedTemporaryFile(dir=cache.parent, prefix='agents-', suffix='.log', delete=False) as log:
            child = subprocess.Popen([sys.executable,'-u',__file__,*args], start_new_session=True,
                                     stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
            print('supervisor',child.pid,'log',log.name)
        sys.exit(0)
    if args == ['--bench']:
        benchmark()
        sys.exit(0)
    if args and args[0]=='--draft':
        # A single bounded suggestion for review, no repository or tool access.
        batch = json.loads(cache.with_name('kaminet-catalog.json').read_text())
        if not 0 <= time.time()-batch['time'] <= 1800:
            sys.exit('Refresh --catalog first')
        path,lo,hi,task = args[1:]
        if not re.fullmatch(r'(tests|kernel|graphics|arch/xtensa)/[a-z_]+\.(c|mk)', path):
            sys.exit('Not a source file')
        source = subprocess.check_output(['git','ls-files','--error-unmatch',path],text=True).strip()
        if source != path or Path(path).is_symlink():
            sys.exit('Expected tracked source')
        excerpt=''.join(Path(path).read_text().splitlines(True)[int(lo)-1:int(hi)])
        if not 0 < len(excerpt) <= 6000:
            sys.exit('Limit draft to 6000 characters')
        batch.update(failed=[])
        for model in rank(batch):
            print('draft',model,path)
            body=dict(model=model,max_tokens=1200,messages=[dict(role='user',content=task+' Return only minimal unified diff for '+path+'\n'+excerpt)])
            try:
                reply=api('/chat/completions',body)
                choice=reply['choices'][0]
                text=choice['message']['content']
                if choice['finish_reason']=='stop' and text and '+' in text:
                    with tempfile.NamedTemporaryFile(dir=cache.parent,prefix='draft-',suffix='.diff',mode='w',delete=False) as out:
                        out.write(text)
                    print(out.name,'tokens',(reply.get('usage') or {}).get('completion_tokens'))
                    sys.exit(0)
            except (requests.RequestException,ValueError,TypeError,KeyError,IndexError) as exc:
                print(type(exc).__name__)
            batch['ids']=catalog(batch['ids'])
        sys.exit('No draft')
    if args and args[0] == '--catalog':
        ids = catalog()
        print('catalog', len(ids), 'shortlist', [m for m in pool if m in ids])
        if any(m not in ids for m in args[1:]) or len(args)>4:
            sys.exit('Specify up to three listed models')
        with cf.ThreadPoolExecutor(3) as executor:
            tests = list(executor.map(probe, args[1:]))
        cache.parent.mkdir(exist_ok=True)
        cache.with_name('kaminet-catalog.json').write_text(json.dumps(dict(time=time.time(),ids=ids,tests=tests)))
        sys.exit(0)
    refresh = '--refresh' in args
    tasks = [s for s in args if s not in ('--refresh','--complex','--selected')]
    if any(re.search(r'esptool|/dev/tty|dialout|write_flash|erase_flash|прошить|записать flash', s, re.I) for s in tasks):
        sys.exit('Host jobs only')
    if len(tasks)>3:
        sys.exit(__doc__)
    with cf.ThreadPoolExecutor(3) as executor:
        data = json.loads(cache.read_text()) if cache.exists() else {}
        if '--selected' in args:
            batch = json.loads(cache.with_name('kaminet-catalog.json').read_text())
            if not 0 <= time.time()-batch['time'] <= 1800:
                sys.exit('Refresh --catalog first')
            failed = data.get('failed',[]) if data.get('time') == batch['time'] else []
            data = dict(batch, failed=failed, runs=data.get('runs',[]))
            save(data)
        elif refresh or time.time()-data.get('time',0)>1800:
            ids = catalog()
            tests = list(executor.map(probe, [m for m in pool if m in ids]))
            data = dict(time=time.time(), ids=catalog(ids) if any('error' in r for r in tests) else ids, tests=tests, failed=[], runs=data.get('runs', []))
            save(data)
        if len(rank(data)) < 3 and '--selected' not in args:
            reserve = ['gpt-6.1-sol','qwen3-coder-plus','glm-5.4','qwen3.8-max','gemini-3.5-flash-lite']
            available = [m for m in reserve if m in data['ids'] and not any(r['model']==m for r in data['tests'])]
            data['tests'].extend(executor.map(probe,available))
            save(data)
        routes = rank(data)
        print('catalog', len(data['ids']), 'routes', routes, flush=True)
        if not routes:
            sys.exit('No verified route')
        configure(routes)
        dispatch(executor,data,tasks)
        if rank(data):
            configure(rank(data))
