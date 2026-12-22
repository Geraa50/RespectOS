"""PYTHONPATH=tools python3 -m tests.watch"""
import concurrent.futures as cf
import os
from pathlib import Path
import sys
import tempfile
from time import monotonic
from unittest.mock import patch
import kaminet as k

event = '''print('{"type":"text","part":{"text":"x"}}')\n'''
finish = '''print('{"type":"step_finish"}')\n'''


def check(script, expected):
    start = monotonic()
    result = k.watch([sys.executable, '-uc', 'import os,time,signal\n'+script], limits=(.4,.5,.9))
    elapsed = monotonic()-start
    print(expected, result, round(elapsed, 2))
    assert result == expected and elapsed < 1.6
    assert elapsed >= {'first':.4, 'idle':.5, 'hard':.9}.get(result,0)
    return result


with tempfile.TemporaryDirectory() as tmp, cf.ThreadPoolExecutor(3) as executor:
    pause = 'time.sleep(10)'
    slow = executor.submit(check, pause, 'first')
    fast = executor.submit(check, event+finish, 'ok')
    assert next(cf.as_completed([slow, fast])) is fast
    fast.result(); slow.result()
    check(event+'while True:\n    time.sleep(.04)\n    '+event, 'idle')
    check('for i in range(100):\n    time.sleep(.05)\n    '+event.replace('"x"','"%s"').replace("')", "' % i)"), 'hard')
    path = Path(tmp)/'child'
    check(f'''if not os.fork():
    signal.signal(signal.SIGTERM,signal.SIG_IGN)
    open('{path}','w').write(str(os.getpid()))
time.sleep(10)''', 'first')
    assert not Path('/proc',path.read_text()).exists()
    models = ['a','b']
    data = dict(ids=models, failed=[], tests=[dict(model=m,stage='pass',seconds=i) for i,m in enumerate(models)])
    def run(job):
        _, prompt, model = job
        if model == 'a':
            return check(f"open('{path}','w').write('partial')\n"+pause, 'first'), {}
        assert 'Interrupted' in prompt and path.read_text() == 'partial'
        return 'ok', {}
    with patch.object(k,'run',run), patch.object(k,'save'), patch.object(k,'catalog',return_value=models):
        k.dispatch(executor,data,['host'])
        assert data['failed'] == ['a']

usage = {}
step = '''print('{"type":"step_finish","part":{"id":"a","tokens":{"output":15,"input":8}}}')\n'''
assert k.watch([sys.executable,'-uc',event+step+step], limits=(1,1,None), usage=usage) == 'ok'
assert usage == {'output':15, 'input':8}
call = dict(id='one', function=dict(name='limits',arguments='{}'))
def response(message, count):
    return {'choices':[{'message':message}], 'usage':{'completion_tokens':count}}
with patch.object(k,'api',side_effect=[response(dict(tool_calls=[call]),10),response(dict(content='i<=size&&len<=size-i'),12)]):
    result = k.probe('fake')
    assert result['output_tokens'] == 22 and result['stage'] == 'pass'
