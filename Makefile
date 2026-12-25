.PHONY: help start stop status logs test test-cli test-web test-load demo

help:
	@echo "make start           Запустить рабочее место и локальный просмотр"
	@echo "make start IP=...    Открыть просмотр в сети и создать QR-код"
	@echo "make status / logs   Состояние служб или последние сообщения"
	@echo "make stop            Остановить службы с сохранением данных"
	@echo "make test            Проверить консольный и веб-клиенты"
	@echo "make test-load       Проверить миллион строк и 32 запроса"
	@echo "make demo            Выполнить контрольный пример в консоли"

export IP
start:
	sh scripts/defense.sh start "$$IP"

stop status logs:
	sh scripts/defense.sh $@

test: test-cli test-web

test-cli:
	sh scripts/test.sh

test-web:
	sh scripts/test-web.sh

test-load:
	sh scripts/test-web.sh --load

demo:
	sh scripts/demo.sh

.NOTPARALLEL:
