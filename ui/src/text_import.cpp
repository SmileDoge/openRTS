// The import of models in Russian: what the importers say of a file
// (assets/import_message.hpp: every ImportText is here, tests/ui_text_test.cpp
// goes over them), "%s" kept in their order.

#include "text_tables.hpp"

#include <iterator>

namespace openrts::ui {
namespace {

constexpr TextPair texts[] = {
    // The file is not taken.
    {"not a glTF file, or a damaged one", "это не glTF, или файл повреждён"},
    {"not an OBJ file, or a damaged one", "это не OBJ, или файл повреждён"},
    {"not an FBX file, or a damaged one", "это не FBX, или файл повреждён"},
    {"an FBX of too old a version: save it again as FBX 2014 or later", "слишком старая версия FBX: сохраните как FBX 2014 или новее"},
    {"the file is cut short: copy or export it again", "файл обрезан: скопируйте или выгрузите его заново"},
    {"the file is damaged: export it again", "файл повреждён: выгрузите его заново"},
    {"it needs the glTF extension %s, which openRTS does not read: export it without",
     "нужно расширение glTF %s, openRTS его не читает: выгрузите без него"},
    {"its geometry is compressed (%s): export it without the compression", "геометрия сжата (%s): выгрузите без сжатия"},
    {"%s is not beside the model", "рядом с моделью нет файла %s"},
    {"nothing to draw in it: no faces", "рисовать нечего: в файле нет граней"},
    {"too detailed: %s triangles, openRTS takes up to %s", "слишком подробная: треугольников %s, openRTS берёт до %s"},
    {"the file takes too much memory", "файл занимает слишком много памяти"},
    // Taken, with a word about it.
    {"no texture %s beside the model: its colour is drawn instead", "рядом с моделью нет текстуры %s: вместо неё цвет материала"},
    {"the texture %s is damaged: its colour is drawn instead", "текстура %s повреждена: вместо неё цвет материала"},
    {"the texture %s is of a kind openRTS does not read: save it as PNG", "текстуру %s openRTS не читает: сохраните её как PNG"},
    {"%s: its maps are shifted or tiled differently, all drawn as the first", "%s: карты сдвинуты или повторены по-разному, все рисуются как первая"},
    {"%s: of its layered textures one is drawn", "%s: из слоёв текстур рисуется один"},
    {"the material %s is not in the .mtl file", "материала %s нет в файле .mtl"},
    {"no materials in the file %s", "в файле %s нет материалов"},
    {"points and lines are left out", "точки и линии пропущены"},
    {"curved surfaces are left out: export them as polygons", "кривые поверхности пропущены: выгрузите их полигонами"},
    {"the skeleton is left out: drawn as it stands", "скелет пропущен: модель рисуется как стоит"},
    {"shape keys (morph targets) are left out", "ключи формы (морфы) пропущены"},
    {"scale animations are left out", "анимация масштаба пропущена"},
    {"the bump map %s is left out: a normal map is what openRTS draws", "карта рельефа %s пропущена: нужна карта нормалей"},
    {"the file breaks its format's rules: read as far as it goes", "файл нарушает правила формата: прочитан как есть"},
    {"%s vertices with broken numbers: their faces are left out", "вершин с испорченными числами: %s, их грани пропущены"},
    {"%s faces with wrong vertex numbers are left out", "граней с неверными номерами вершин: %s, они пропущены"},
    {"very detailed: %s triangles", "очень подробная: треугольников %s"},
    {"its unit is not in the file: metres taken by its size", "единиц в файле нет: по размеру взяты метры"},
    {"its unit is not in the file: centimetres taken by its size", "единиц в файле нет: по размеру взяты сантиметры"},
    {"its unit is not in the file: millimetres taken by its size", "единиц в файле нет: по размеру взяты миллиметры"},
    {"which way is up is not in the file: Z taken by its shape", "где верх, в файле не сказано: по форме взята ось Z"},
};

} // namespace

std::span<const TextPair> import_texts() { return texts; }

} // namespace openrts::ui
