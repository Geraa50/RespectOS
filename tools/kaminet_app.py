# /// script
# requires-python = ">=3.11"
# dependencies = ["playwright==1.66.1"]
# ///
"""Open Telegram Web for manual Kaminet access in a dedicated local profile."""
import os
from pathlib import Path
import sys

from playwright.sync_api import Error, sync_playwright


def open_profile(firefox, profile, *, headless=False):
    profile.mkdir(mode=0o700, parents=True, exist_ok=True)
    info = profile.lstat()
    if profile.is_symlink() or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise SystemExit('Проверьте владельца и права профиля Telegram Web (700).')
    return firefox.launch_persistent_context(
        user_data_dir=profile, headless=headless,
        accept_downloads=False, no_viewport=True)


def main():
    os.umask(0o077)
    if os.getenv('DEBUG') or os.getenv('PWDEBUG'):
        sys.exit('Отключите DEBUG и PWDEBUG перед входом в Telegram.')
    profile = Path.home()/'.local/share/respectos/kaminet/telegram-web'
    with sync_playwright() as pw:
        if not Path(pw.firefox.executable_path).is_file():
            sys.exit('Установите Firefox: uv run --no-project --with playwright==1.66.1 playwright install firefox')
        print('Войдите в Telegram Web и откройте бота Kaminet. Для выхода закройте окно браузера.')
        context = open_profile(pw.firefox, profile)
        try:
            page = context.pages[0] if context.pages else context.new_page()
            page.goto('https://web.telegram.org/k/', wait_until='commit')
            context.wait_for_event('close', timeout=0)
        finally:
            context.close()


if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        pass
    except Error as exc:
        sys.exit(f'Ошибка Playwright ({type(exc).__name__}). Проверьте сеть, графический сеанс и не открыт ли профиль в другом окне.')
