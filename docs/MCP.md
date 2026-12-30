# FarReach MCP

Сервер farreach зарегистрирован в пользовательском Codex. Он работает через stdio. Для обмена с редактором используются локальные файлы запросов в %LOCALAPPDATA%\FarReach\Bridge. Сетевой порт не открывается.

## Подключение

1. Откройте редактор и нажмите FARREACH / HUB → Подключить MCP. Hub покажет PID. Для отдельного окна можно сразу вызвать connect с launch=true.
2. В клиенте вызовите editors, затем connect с нужным pid. Когда окно одно, pid опционален. Если клиент был запущен до регистрации сервера, откройте новый сеанс Codex.
3. Вызовите state перед изменениями. Проверяйте путь проекта и номера объектов. Редактор открывает доступ только на время жизни этого процесса. Подключайте доверенный локальный клиент.

| Инструмент | Действие |
|---|---|
| editors / connect | Список подключаемых окон и выбор PID |
| state | Текущие объекты, выбранный ID, камера, состояние Play и число ожидающих импортов |
| project | new принимает новый абсолютный путь к папке, open — путь .frproj, save без пути сохраняет текущий проект. replace=true позволяет сменить проект без сохранения |
| object_edit | create, update, delete. ID с нуля. После удаления заново запросите state |
| model_import | Асинхронно импортирует GLB или glTF по абсолютному пути. Проверьте loading и logs |
| playback | play, pause, step, resume, stop |
| logs / screenshot | Журнал редактора и PNG с интерфейсом |
| build | Штатный экспорт в новую папку по абсолютному пути |

Пример аргументов object_edit для выбранного объекта

```json
{"action":"update","id":0,"fields":{"tag":"Player","body":3,"follow":0,"params":{"speed":5}}}
```

В fields поддерживаются name, tag, position, rotation, size, offset, color, scale, mass, power, spin, follow, light, enabled, trigger, params, script и body. Векторы задаются массивом из трёх чисел. body принимает 0 без физики, 1 статический, 2 динамический, 3 персонаж. script указывает существующий Lua внутри проекта. Изменения редактора применяются в режиме Stop.

## Повторная установка после переноса

Из папки Engine в PowerShell

```powershell
python -m venv ..\work\mcp-env
..\work\mcp-env\Scripts\python.exe -m pip install -r mcp\requirements.txt
codex mcp add farreach -- (Resolve-Path ..\work\mcp-env\Scripts\python.exe).Path (Resolve-Path mcp\server.py).Path
```

Для удаления регистрации используйте `codex mcp remove farreach`. Игры и редактор работают без подключения MCP.

