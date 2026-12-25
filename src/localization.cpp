#include "localization.h"
#include <array>
#include <cstddef>

namespace {
bool spanish = false;
constexpr size_t text_count = static_cast<size_t>(Text::Count);
const std::array<const char*, text_count> english = {
    "Previous", "Next", "Page",
    "Scan", " Yes ", " No ", "Bar BACKGROUND color:", "Bar TEXT color:",
    "Black", "Red", "Green", "Yellow", "Blue", "Magenta", "Cyan", "White",
    "Delete", "Error", "Colors are not supported by this terminal.",
    "Usage: treefiles [--headless] [--page-size N] [--lang en|es] [--save-settings] [--sort size|name|mtime] [--order asc|desc] [--filter TEXT] [--ext EXT] [directory]\n"
    "  --page-size N  Entries per directory page (default: 1000 on screen, 30 headless).\n"
    "                 Positive integer, maximum 2147483647.\n"
    "  --lang en|es   Interface language (default: en).\n"
    "  --sort KEY     Sort by size, name, or mtime (default: size).\n"
    "  --order DIR    Sort ascending or descending (default: desc).\n"
    "                 S cycles sort key; T toggles order.\n"
    "  --filter TEXT  Match filename substrings (ASCII case-insensitive); combine with --ext.\n"
    "  --ext EXT      Match the final extension (ASCII case-insensitive), with or without a dot.\n"
    "                 / edits both filters; F clears both. Non-ASCII bytes match exactly.\n"
    "  --export FORMAT DIR  Export direct children as JSON or CSV (CSV requires --output).\n"
    "  --output FILE  Write export to a file atomically; JSON defaults to stdout.\n"
    "  --headless     Read events from stdin and print state frames.\n"
    "  --save-settings Save the effective language and page size for future runs.\n"
    "Settings priority: defaults, config.ini, then command-line options.\n"
    "                 Enter navigates, Backspace returns to parent, O enters a path.\n"
    "                 Headless: ENTER, BACKSPACE, CD <path>, REFRESH, SORT <key> <order>, FILTER <text>, EXT <ext>, CLEAR_FILTER.\n"
    "  --version      Show the application version.\n"
    "  --help, -h     Show this help.\n",
    "--page-size requires a positive integer from 1 to 2147483647.",
    "--lang requires en or es.",
    "Unknown option: ", "Use --help for usage.", "Not a readable directory: ",
    "Cannot read color settings: ", "Cannot save color settings: ",
    "Cannot open this path", "Cannot run xdg-open: ", "bytes", "Invalid COLOR event.",
    "Scan completed with omitted items", "Scan diagnostics", "Press any key",
    "partial", "unavailable",
    "Directory path (relative to the current root or absolute):", "Tab completes, ↑ ↓ choose, Enter goes, Esc cancels",
    "Cannot change directory: ", "Scanning", "Cancelling scan", "Replacing scan",
    "showing previous snapshot", "directories", "entries", "bytes",
    "Delete is disabled while scanning", "Scan cancelled", "Scan failed; previous view remains",
    "[Esc] cancel scan",
    "--sort requires size, name, or mtime.",
    "--order requires asc or desc.", "Invalid SORT event.",
    "Sort", "size", "name", "mtime",
    "Filter", "Filename contains:", "Extension:", "Tab changes field; Enter applies; Esc cancels",
    "--filter requires a value.", "--ext requires a value.", "Invalid filter event.",
    "--export requires json or csv.", "--export cannot be combined with --headless or --save-settings.",
    "--export requires exactly one directory argument.", "CSV export requires --output PATH.",
    "Invalid or duplicate export option.", "Cannot write export output: ",
    "Move to the Recycle Bin", "It cannot go to the Recycle Bin. Delete PERMANENTLY",
    "Enter", "Backspace", "Space", "Del", "PgUp PgDn", "Home End",
    "Go in", "Open", "See more", "Go up", "Delete", "Sort", "Search",
    "Clear search", "Warnings", "Help", "Quit",
    "Moving around", "Files and folders", "List", "Click an option or press its key. Esc closes",
    "Move", "Previous or next screen", "Start or end", "Unfold folder", "Fold folder", "Go to another path", "Next page",
    "Previous page", "Open with its program", "Reverse the order", "Measure again", "Bar color",
    "Sample  1.5 GB", "Enter chooses, Esc cancels",
    "Largest files", "Back to folders", "Mark", "Unmark all", "Options menu", "Drives",
    "Show in the file manager", "Copy path", "Go to its folder", "items", "more", "files", "Files",
    "Nothing to show", "Cannot copy to the clipboard.", "Where do you want to look?",
    "Current folder", "Your folder", "free of", "Enter opens, Esc closes"
};
const std::array<const char*, text_count> spanish_text = {
    "Anterior", "Siguiente", "Pag",
    "Escaneo", " S\u00ed ", " No ", "Color de FONDO barra:", "Color de TEXTO barra:",
    "Negro", "Rojo", "Verde", "Amarillo", "Azul", "Magenta", "Cian", "Blanco",
    "Borrar", "Error", "Colores no soportados en esta terminal.",
    "Uso: treefiles [--headless] [--page-size N] [--lang en|es] [--save-settings] [--sort size|name|mtime] [--order asc|desc] [--filter TEXT] [--ext EXT] [directorio]\n"
    "  --page-size N  Elementos por p\u00e1gina y directorio (predeterminado: 1000 en pantalla, 30 headless).\n"
    "                 Entero positivo, m\u00e1ximo 2147483647.\n"
    "  --lang en|es   Idioma de la interfaz (predeterminado: en).\n"
    "  --sort KEY     Ordena por tama\u00f1o, nombre o mtime (predeterminado: size).\n"
    "  --order DIR    Orden ascendente o descendente (predeterminado: desc).\n"
    "                 S cambia el criterio; T alterna el sentido.\n"
    "  --filter TEXT  Busca texto en nombres (ignora may\u00fasculas ASCII); combinar con --ext.\n"
    "  --ext EXT      Filtra por extensi\u00f3n final (ignora may\u00fasculas ASCII), con o sin punto.\n"
    "                 / edita ambos filtros; F los borra. Los bytes no ASCII coinciden exactamente.\n"
    "  --export FORMAT DIR  Exporta los hijos directos como JSON o CSV (CSV requiere --output).\n"
    "  --output FILE  Escribe la exportaci\u00f3n de forma at\u00f3mica; JSON usa stdout por defecto.\n"
    "  --headless     Lee eventos de stdin e imprime el estado.\n"
    "  --save-settings Guarda el idioma y tama\u00f1o efectivos para futuras sesiones.\n"
    "Prioridad: valores por defecto, config.ini y opciones CLI.\n"
    "                 Enter navega, Backspace vuelve al padre, O escribe una ruta.\n"
    "                 Headless: ENTER, BACKSPACE, CD <ruta>, REFRESH, SORT <key> <order>, FILTER <texto>, EXT <ext>, CLEAR_FILTER.\n"
    "  --version      Muestra la versi\u00f3n de la aplicaci\u00f3n.\n"
    "  --help, -h     Muestra esta ayuda.\n",
    "--page-size requiere un entero positivo de 1 a 2147483647.",
    "--lang requiere en o es.",
    "Opci\u00f3n desconocida: ", "Usa --help para ver la ayuda.", "No se puede leer el directorio: ",
    "No se pueden leer los colores guardados: ", "No se pueden guardar los colores: ",
    "No se puede abrir esta ruta", "No se puede ejecutar xdg-open: ", "bytes", "Evento COLOR no v\u00e1lido.",
    "Escaneo terminado con elementos omitidos", "Diagn\u00f3sticos del escaneo", "Pulsa cualquier tecla",
    "parcial", "no disponible",
    "Ruta del directorio (relativa a la ra\u00edz actual o absoluta):", "Tab completa, ↑ ↓ elige, Intro va, Esc cancela",
    "No se puede cambiar de directorio: ", "Escaneando", "Cancelando escaneo", "Reemplazando escaneo",
    "mostrando la vista anterior", "directorios", "elementos", "bytes",
    "Borrar est\u00e1 deshabilitado durante el escaneo", "Escaneo cancelado", "Fall\u00f3 el escaneo; se conserva la vista anterior",
    "[Esc] cancelar escaneo",
    "--sort requiere size, name o mtime.",
    "--order requiere asc o desc.", "Evento SORT no v\u00e1lido.",
    "Orden", "tama\u00f1o", "nombre", "fecha",
    "Filtro", "El nombre contiene:", "Extensi\u00f3n:", "Tab cambia el campo; Intro aplica; Esc cancela",
    "--filter requiere un valor.", "--ext requiere un valor.", "Evento de filtro no v\u00e1lido.",
    "--export requiere json o csv.", "--export no se puede combinar con --headless o --save-settings.",
    "--export requiere exactamente un directorio.", "La exportaci\u00f3n CSV requiere --output RUTA.",
    "Opci\u00f3n de exportaci\u00f3n no v\u00e1lida o duplicada.", "No se pudo escribir la exportaci\u00f3n: ",
    "Mover a la papelera", "No cabe en la papelera o no la admite. Borrar PARA SIEMPRE",
    "Intro", "Retroceso", "Espacio", "Supr", "Re P\u00e1g Av P\u00e1g", "Inicio Fin",
    "Entrar", "Abrir", "Ver m\u00e1s", "Subir", "Borrar", "Ordenar", "Buscar",
    "Quitar b\u00fasqueda", "Avisos", "Ayuda", "Salir",
    "Moverse", "Archivos y carpetas", "Lista", "Pulsa una opci\u00f3n o su tecla. Esc cierra",
    "Mover", "Pantalla anterior o siguiente", "Principio o final", "Desplegar carpeta", "Recoger carpeta", "Ir a otra ruta", "P\u00e1gina siguiente",
    "P\u00e1gina anterior", "Abrir con su programa", "Invertir el orden", "Volver a medir", "Color de las barras",
    "Ejemplo  1,5 GB", "Intro elige, Esc cancela",
    "M\u00e1s grandes", "Volver a carpetas", "Marcar", "Desmarcar todo", "Men\u00fa de opciones", "Discos",
    "Mostrar en el Explorador", "Copiar la ruta", "Ir a su carpeta", "elementos", "m\u00e1s", "archivos", "Archivos",
    "No hay nada que mostrar", "No se puede copiar al portapapeles.", "\u00bfD\u00f3nde quieres mirar?",
    "Carpeta actual", "Tu carpeta", "libres de", "Intro abre, Esc cierra"
};
}

bool set_language(const std::string& code) {
    if (code != "en" && code != "es") return false;
    spanish = code == "es";
    return true;
}

const char* language_code() { return spanish ? "es" : "en"; }

const char* text(Text key) {
    return (spanish ? spanish_text : english).at(static_cast<size_t>(key));
}
