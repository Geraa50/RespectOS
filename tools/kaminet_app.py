# /// script
# requires-python = ">=3.11"
# dependencies = ["telethon==1.46.0", "playwright==1.66.1"]
# ///
"""Local, interactive Telegram Mini App launcher. Never print WebView URLs."""
import asyncio
from getpass import getpass
import json
import os
from pathlib import Path
import re
import sys
from urllib.parse import urlsplit

from playwright.async_api import async_playwright
from telethon import TelegramClient, functions, types, utils


def parse(link):
    match = re.fullmatch(r'https://t.me/([A-Za-z0-9_]{5,32})(?:/([A-Za-z0-9_]{1,64}))?/?'
                         r'(?:\?startapp(?:=([A-Za-z0-9_-]{0,512}))?)?', link)
    if not match:
        raise SystemExit('Нужна публичная ссылка https://t.me/botname[/appname]')
    return match.groups()


def request(bot, app, start):
    if not bot.bot:
        raise SystemExit('Это не бот')
    user = utils.get_input_user(bot)
    args = dict(peer=utils.get_input_peer(bot), platform='web', start_param=start or None)
    if app:
        return functions.messages.RequestAppWebViewRequest(
            app=types.InputBotAppShortName(user, app), write_allowed=False, **args)
    return functions.messages.RequestMainWebViewRequest(bot=user, **args)


def origin(url):
    parts = urlsplit(url)
    if parts.scheme != 'https' or not re.fullmatch('[a-zA-Z0-9.-]+', parts.netloc):
        raise SystemExit('Неверный адрес Mini App')
    return 'https://' + parts.netloc.lower()


async def main():
    if not sys.stdin.isatty() or os.getenv('DEBUG') or os.getenv('PWDEBUG'):
        raise SystemExit('Запустите локально в терминале без DEBUG и PWDEBUG')
    os.umask(0o077)
    directory = Path.home()/'.local/share/respectos/kaminet'
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    file = directory/'config.json'
    session = directory/'telegram.session'
    for path in (directory, file, session):
        if path.is_symlink() or (path.exists() and (path.stat().st_uid != os.getuid() or path.stat().st_mode & 0o077)):
            raise SystemExit('Проверьте владельца и права каталога 700 и файлов 600')
    if file.exists():
        cfg = json.loads(file.read_text())
    else:
        cfg = dict(link=input('Ссылка на Mini App Kaminet: ').strip(),
                   api_id=int(input('Telegram api_id: ')), api_hash=getpass('Telegram api_hash: ').strip())
    name, app, start = parse(cfg['link'])
    async with async_playwright() as pw:
        if not Path(pw.chromium.executable_path).is_file():
            raise SystemExit('Сначала установите Chromium по инструкции в CONTEXT.md')
        client = TelegramClient(str(session), cfg['api_id'], cfg['api_hash'], receive_updates=False)
        try:
            await client.start(phone=lambda: getpass('Телефон: '), code_callback=lambda: getpass('Код: '),
                               password=lambda: getpass('2FA: '))
            bot = await client.get_entity('@'+name)
            if cfg.get('bot_id',bot.id) != bot.id:
                raise SystemExit('ID бота изменился')
            view = await client(request(bot, app, start))
        finally:
            await client.disconnect()
        host = origin(view.url)
        if file.exists():
            if cfg['origin'] != host:
                raise SystemExit('Домен Mini App изменился')
        else:
            if input(f'Проверьте @{name} → {host}. Доверяете? [да/нет] ') != 'да':
                return
            with file.open('x') as out:
                json.dump(dict(cfg, bot_id=bot.id, origin=host), out)
        browser = await pw.chromium.launch(headless=False, chromium_sandbox=True)
        page = await browser.new_page(accept_downloads=False)
        await page.goto(view.url, wait_until='domcontentloaded')
        if not page.is_closed():
            await page.wait_for_event('close', timeout=0)
        await browser.close()


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except Exception as exc:
        sys.exit('Ошибка запуска: '+type(exc).__name__)
