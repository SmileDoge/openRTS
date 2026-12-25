// The consist editor's texts in Russian (docs/consist-editor.md;
// editor/src/consist.cpp, consist_window.cpp): the key is the English text
// as the code writes it (tr, trf), printf conversions kept in their order.

#include "text_tables.hpp"

#include <iterator>

namespace openrts::ui {
namespace {

constexpr TextPair texts[] = {
    // The menu, the window's bar.
    {"Consist editor", "Редактор составов"},
    {"New consist", "Новый состав"},
    {"Open a consist...", "Открыть состав…"},
    {"Open a consist", "Открыть состав"},
    {"Save the consist", "Сохранить состав"},
    {"Save as...", "Сохранить как…"},
    {"Save the consist as", "Сохранить состав как"},
    {"Show on the track", "Показать на пути"},
    {"Take off the track", "Убрать с пути"},
    {"The consist stands on the track beside the Edit camera.", "Состав стоит на пути рядом с камерой вкладки «Мир»."},
    {"The consist is taken off the track.", "Состав убран с пути."},
    {"the game cannot show a consist here", "здесь игра не может показать состав"},
    {"Not shown on the track: %s", "На пути не показан: %s"},
    {"the consist is empty: nothing to show", "состав пуст: показывать нечего"},
    {"No consist is open.", "Состав не открыт."},
    {"Name:", "Имя:"},
    {"Changed, not saved.", "Изменён, не сохранён."},
    {"Saved.", "Сохранён."},
    {"A new consist, in no file yet.", "Новый состав, файла пока нет."},
    {"File: %s", "Файл: %s"},
    {"A new consist: add cars from the list on the left.", "Новый состав: добавляйте вагоны из списка слева."},
    {"Opened: %s", "Открыт: %s"},
    // The cars to take.
    {"Cars to take", "Подвижной состав"},
    {"Search (a name or a folder)", "Поиск (имя или папка)"},
    {"Locomotives", "Локомотивы"},
    {"Wagons", "Вагоны"},
    {"The game's files are not read yet.", "Файлы игры ещё не прочитаны."},
    {"The first %zu shown: narrow the search.", "Показаны первые %zu: уточните поиск."},
    {"Found: %zu of %zu", "Найдено: %zu из %zu"},
    {"its file is not there", "его файла нет"},
    {"not read: %s", "не читается: %s"},
    {"%s, %.2f m, %.1f t, %d axles", "%s, %.2f м, %.1f т, осей: %d"},
    {"passenger car", "пассажирский вагон"},
    {"freight car", "грузовой вагон"},
    {"tender", "тендер"},
    {"car", "вагон"},
    {"Double click: to the end.", "Двойной щелчок: в конец."},
    {"Add to the end", "В конец состава"},
    {"Put before the chosen car", "Перед выбранным вагоном"},
    // The consist: from the side, the table.
    {"The consist from the side: its head on the left", "Состав сбоку: голова слева"},
    {"Car %zu: drop it on the car whose place it takes", "Вагон %zu: отпустите на вагоне, чьё место он займёт"},
    {"No cars yet: add one from the list on the left.", "Вагонов пока нет: добавьте из списка слева."},
    {"Folder", "Папка"},
    {"Mass, t", "Масса, т"},
    {"Turned", "Развёрнут"},
    {"(no file named)", "(файл не назван)"},
    {"Towards the head", "К голове"},
    {"Towards the tail", "К хвосту"},
    {"Turn round", "Развернуть"},
    {"Copy the car", "Копия вагона"},
    {"Remove the car", "Убрать вагон"},
    {"Cars: %zu, of them locomotives: %zu. Length: %.1f m. Mass: %.1f t. Axles: %d.",
     "Вагонов: %zu, из них локомотивов: %zu. Длина: %.1f м. Масса: %.1f т. Осей: %d."},
    {"Not counted (files not read): %zu.", "Не посчитано (файлы не прочитаны): %zu."},
    {"No problems found.", "Проблем не найдено."},
    {"Problems: %zu (a click chooses the car)", "Проблемы: %zu (щелчок выбирает вагон)"},
    // The problems, in the table and in the list.
    {"no locomotive", "нет локомотива"},
    {"names no file", "файл не назван"},
    {"no file", "нет файла"},
    {"file not read", "файл не читается"},
    {"no model named", "модель не названа"},
    {"model missing", "нет модели"},
    {"another coupler behind", "сзади другая сцепка"},
    {"bar coupling", "жёсткая сцепка"},
    {"chain coupling", "винтовая стяжка"},
    {"another coupling", "другая сцепка"},
    {"The consist is empty: add a car", "Состав пуст: добавьте вагон"},
    {"No locomotive in the consist", "В составе нет локомотива"},
    {"Car %zu: its block names no file", "Вагон %zu: в его блоке не назван файл"},
    {"Car %zu (%s): its file is not there: %s", "Вагон %zu (%s): его файла нет: %s"},
    {"Car %zu (%s): its file cannot be read: %s", "Вагон %zu (%s): его файл не читается: %s"},
    {"Car %zu (%s): its file names no model", "Вагон %zu (%s): в его файле не названа модель"},
    {"Car %zu (%s): its model is not there: %s", "Вагон %zu (%s): его модели нет: %s"},
    {"Cars %zu and %zu: different couplers (%s)", "Вагоны %zu и %zu: разные сцепки (%s)"},
    // The steps of the undo.
    {"Add a car", "Добавить вагон"},
    {"Remove a car", "Убрать вагон"},
    {"Move a car", "Переставить вагон"},
    {"Turn a car round", "Развернуть вагон"},
    {"Copy a car", "Скопировать вагон"},
    {"Rename the consist", "Переименовать состав"},
    // Why not.
    {"%s is not a consist: %s", "%s — не состав: %s"},
    {"%s cannot be opened", "%s не открывается"},
    {"%s cannot be written", "%s не записывается"},
    {"the game's files are not read yet", "файлы игры ещё не прочитаны"},
    {"no consist %s among the game's files", "состава %s нет среди файлов игры"},
    {"no consist is open", "состав не открыт"},
    {"give the consist's file a name", "дайте имя файлу состава"},
    {"%s is inside the game's folder: the consist editor never writes there",
     "%s — внутри папки игры: редактор составов туда не пишет никогда"},
    {"choose a car to add", "выберите вагон, который добавить"},
    {"no such car in the consist", "такого вагона в составе нет"},
    {"give the consist a name", "дайте составу имя"},
    // The dialogs.
    {"The consist's name", "Имя состава"},
    {"Create", "Создать"},
    {"Search among the game's consists", "Поиск среди составов игры"},
    {"Open the chosen consist", "Открыть выбранный состав"},
    {"Or a .con file on the disk (its full path)", "Или файл .con на диске (полный путь)"},
    {"Open the file", "Открыть файл"},
    {"The file (its full path)", "Файл (полный путь)"},
    {"Never inside the game's folder: its files are only read.", "Только не внутрь папки игры: её файлы только читаются."},
    {"Unsaved changes", "Несохранённые изменения"},
    {"The consist has changes that are not saved. Go on without them?", "В составе есть несохранённые изменения. Продолжить без них?"},
    {"Go on without saving", "Продолжить без сохранения"},
    {"Back to the consist", "Вернуться к составу"},
    // The viewer's side: the consist on the track.
    {"no track within %d m of the Edit camera", "в %d м от камеры вкладки «Мир» нет пути"},
    {"the route is not loaded yet", "маршрут ещё не загружен"},
    {"editor: the consist put on the track (%.0f m)", "редактор: состав поставлен на путь (%.0f м)"},
    {"editor: the consist taken off the track", "редактор: состав убран с пути"},
};

} // namespace

std::span<const TextPair> consist_texts() {
    return {std::begin(texts), std::end(texts)};
}

} // namespace openrts::ui
