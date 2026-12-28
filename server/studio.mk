.PHONY: studio test-studio studio-apps test-studio-apps test-studio-apps-live test-studio-wasm3
APPS_PYTHON ?= uv run --no-project --with fastapi --with uvicorn --with httpx --with websockets --with ziglang==0.13.0 --with wasmtime==30.0.0 --with pyserial==3.5 python

studio-apps:
	npm --prefix studio run build
	$(APPS_PYTHON) -B -m server.studio --apps fixture

test-studio-apps:
	$(APPS_PYTHON) -B -m unittest server.test_app_builder server.test_app_validation server.test_apps server.test_device

test-studio-wasm3: build/test-s02
	RESPECT_TEST_WASM3=1 $(APPS_PYTHON) -B -m unittest -v server.test_apps.AppsTests.test_compatible_package_runs_in_wasm3

test-studio-apps-live:
	RESPECT_TEST_DOCKER=1 $(APPS_PYTHON) -B -m unittest server.test_app_builder server.test_app_validation server.test_apps server.test_device
	$(APPS_PYTHON) -B -m server.apps_e2e
STUDIO_PYTHON ?= uv run --no-project --with fastapi --with uvicorn --with httpx --with websockets python

studio:
	npm --prefix studio run build
	$(STUDIO_PYTHON) -m server.studio --port "$(PORT)"

test-studio:
	$(STUDIO_PYTHON) -m unittest discover -s server -p 'test_studio*.py'
	npm --prefix studio test
