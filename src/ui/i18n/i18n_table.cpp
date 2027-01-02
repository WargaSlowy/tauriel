// Translations for every tr() string in the app, compiled into the
// binary: no translation toolchain, no resource loading. When you add a
// tr() string, add a row here with the five columns below or the UI
// simply falls back to English.
// Columns: id, ar, fr, nl, es (English is the source text itself).
#include "tauriel/ui/i18n/i18n_table.hpp"

#include <array>
#include <cstdint>
#include <cstring>

namespace tauriel::i18n {

namespace {

struct Entry {
  const char* context;
  const char* source;
  std::array<const char*, 5> tr;  // id, ar, fr, nl, es
};

constexpr std::array
    kTable =
        {
            Entry{
                .context = "tauriel::AppsPage",
                .source = "%1 entries · %2 disabled",
                .tr =
                    {
                        "%1 entri · %2 nonaktif",
                        "%1 عنصر · %2 معطّل",
                        "%1 entrées · %2 désactivées",
                        "%1 items · %2 uitgeschakeld",
                        "%1 entradas · %2 desactivadas",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "%1 packages · %2 · %3",
                .tr =
                    {
                        "%1 paket · %2 · %3",
                        "%1 حزمة · %2 · %3",
                        "%1 paquets · %2 · %3",
                        "%1 pakketten · %2 · %3",
                        "%1 paquetes · %2 · %3",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "(gone)",
                .tr =
                    {
                        "(hilang)",
                        "(مفقود)",
                        "(disparu)",
                        "(verdwenen)",
                        "(desaparecido)",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "(no child processes)",
                .tr =
                    {
                        "(tidak ada proses anak)",
                        "(لا توجد عمليات فرعية)",
                        "(aucun processus enfant)",
                        "(geen kindprocessen)",
                        "(sin procesos hijos)",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "(not available)",
                .tr =
                    {
                        "(tidak tersedia)",
                        "(غير متوفر)",
                        "(indisponible)",
                        "(niet beschikbaar)",
                        "(no disponible)",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "(unreadable)",
                .tr =
                    {
                        "(tidak terbaca)",
                        "(غير قابل للقراءة)",
                        "(illisible)",
                        "(onleesbaar)",
                        "(ilegible)",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "ARCHITECTURE",
                .tr =
                    {
                        "ARSITEKTUR",
                        "البنية",
                        "ARCHITECTURE",
                        "ARCHITECTUUR",
                        "ARQUITECTURA",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "ARE YOU SURE?",
                .tr =
                    {
                        "APAKAH ANDA YAKIN?",
                        "هل أنت متأكد؟",
                        "ÊTES-VOUS SÛR ?",
                        "WEET U HET ZEKER?",
                        "¿ESTÁ SEGURO?",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "CANCEL",
                .tr =
                    {
                        "BATAL",
                        "إلغاء",
                        "ANNULER",
                        "ANNULEREN",
                        "CANCELAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "CHILDREN",
                .tr =
                    {
                        "ANAK",
                        "الفرعية",
                        "ENFANTS",
                        "KINDEREN",
                        "HIJOS",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "CLOSE",
                .tr =
                    {
                        "TUTUP",
                        "إغلاق",
                        "FERMER",
                        "SLUITEN",
                        "CERRAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "CMD",
                .tr =
                    {
                        "CMD",
                        "CMD",
                        "CMD",
                        "CMD",
                        "CMD",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "COMMAND",
                .tr =
                    {
                        "PERINTAH",
                        "الأمر",
                        "COMMANDE",
                        "COMMANDO",
                        "COMANDO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "COMMENT",
                .tr =
                    {
                        "KOMENTAR",
                        "التعليق",
                        "COMMENTAIRE",
                        "OPMERKING",
                        "COMENTARIO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "DELETE",
                .tr =
                    {
                        "HAPUS",
                        "حذف",
                        "SUPPRIMER",
                        "VERWIJDEREN",
                        "ELIMINAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "DELETE %1?",
                .tr =
                    {
                        "HAPUS %1?",
                        "حذف %1؟",
                        "Supprimer %1 ?",
                        "%1 verwijderen?",
                        "¿Eliminar %1?",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "DESCRIPTION",
                .tr =
                    {
                        "DESKRIPSI",
                        "الوصف",
                        "DESCRIPTION",
                        "OMSCHRIJVING",
                        "DESCRIPCIÓN",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "EDIT",
                .tr =
                    {
                        "UBAH",
                        "تعديل",
                        "MODIFIER",
                        "BEWERKEN",
                        "EDITAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "ENABLED",
                .tr =
                    {
                        "AKTIF",
                        "مفعّل",
                        "ACTIVÉ",
                        "INGESCHAKELD",
                        "ACTIVADO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "ERROR",
                .tr =
                    {
                        "GALAT",
                        "خطأ",
                        "ERREUR",
                        "FOUT",
                        "ERROR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "EXEC",
                .tr =
                    {
                        "EXEC",
                        "EXEC",
                        "EXEC",
                        "EXEC",
                        "EXEC",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "FIELD",
                .tr =
                    {
                        "FIELD",
                        "الحقل",
                        "CHAMP",
                        "VELD",
                        "CAMPO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "FILTER PACKAGES…",
                .tr =
                    {
                        "FILTER PAKET…",
                        "تصفية الحزم…",
                        "FILTRER LES PAQUETS…",
                        "PAKKETTEN FILTEREN…",
                        "FILTRAR PAQUETES…",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "FORCE KILL",
                .tr =
                    {
                        "BUNUH PAKSA",
                        "قتل قسري",
                        "TUER DE FORCE",
                        "FORCEER STOPPEN",
                        "MATAR A LA FUERZA",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Force kill %1 (pid %2) with SIGKILL?",
                .tr =
                    {
                        "Bunuh paksa %1 (pid %2) dengan SIGKILL?",
                        "قتل قسري لـ %1 (pid %2) بـ SIGKILL؟",
                        "Tuer de force %1 (pid %2) avec SIGKILL ?",
                        "%1 (pid %2) geforceerd stoppen met SIGKILL?",
                        "¿Matar a la fuerza %1 (pid %2) con SIGKILL?",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "GENERIC NAME",
                .tr =
                    {
                        "NAMA GENERIK",
                        "الاسم العام",
                        "NOM GÉNÉRIQUE",
                        "ALGEMENE NAAM",
                        "NOMBRE GENÉRICO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "ICON",
                .tr =
                    {
                        "IKON",
                        "الأيقونة",
                        "ICÔNE",
                        "ICOON",
                        "ICONO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "INSTALL DATE",
                .tr =
                    {
                        "TANGGAL INSTALASI",
                        "تاريخ التثبيت",
                        "DATE D'INSTALLATION",
                        "INSTALLATIEDATUM",
                        "FECHA DE INSTALACIÓN",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "INSTALLED SIZE",
                .tr =
                    {
                        "UKURAN TERPASANG",
                        "حجم التثبيت",
                        "TAILLE INSTALLÉE",
                        "GEÏNSTALLEERDE GROOTTE",
                        "TAMAÑO INSTALADO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Installed Packages",
                .tr =
                    {
                        "Paket Terpasang",
                        "الحزم المثبتة",
                        "Paquets installés",
                        "Geïnstalleerde pakketten",
                        "Paquetes instalados",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "LICENSE",
                .tr =
                    {
                        "LISENSI",
                        "الترخيص",
                        "LICENCE",
                        "LICENTIE",
                        "LICENCIA",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "NAME",
                .tr =
                    {
                        "NAMA",
                        "الاسم",
                        "NOM",
                        "NAAM",
                        "NOMBRE",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "PID",
                .tr =
                    {
                        "PID",
                        "PID",
                        "PID",
                        "PID",
                        "PID",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "PPID",
                .tr =
                    {
                        "PPID",
                        "PPID",
                        "PPID",
                        "PPID",
                        "PPID",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Running Processes",
                .tr =
                    {
                        "Proses Berjalan",
                        "العمليات قيد التشغيل",
                        "Processus en cours",
                        "Actieve processen",
                        "Procesos en ejecución",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "SAVE",
                .tr =
                    {
                        "SIMPAN",
                        "حفظ",
                        "ENREGISTRER",
                        "OPSLAAN",
                        "GUARDAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "STATE",
                .tr =
                    {
                        "STATUS",
                        "الحالة",
                        "ÉTAT",
                        "STATUS",
                        "ESTADO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "STOP IT",
                .tr =
                    {
                        "HENTIKAN",
                        "أوقفه",
                        "ARRÊTER",
                        "STOPPEN",
                        "DETENER",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Startup Apps",
                .tr =
                    {
                        "Aplikasi Startup",
                        "تطبيقات بدء التشغيل",
                        "Applications de démarrage",
                        "Opstartprogramma’s",
                        "Aplicaciones de inicio",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Stop %1 (pid %2) with SIGTERM?",
                .tr =
                    {
                        "Hentikan %1 (pid %2) dengan SIGTERM?",
                        "إيقاف %1 (pid %2) بـ SIGTERM؟",
                        "Arrêter %1 (pid %2) avec SIGTERM ?",
                        "%1 (pid %2) stoppen met SIGTERM?",
                        "¿Detener %1 (pid %2) con SIGTERM?",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "UNINSTALL",
                .tr =
                    {
                        "HAPUS",
                        "إلغاء التثبيت",
                        "DÉSINSTALLER",
                        "VERWIJDEREN",
                        "DESINSTALAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "UNINSTALL %1?\n\n%2",
                .tr =
                    {
                        "HAPUS %1?\n\n%2",
                        "إلغاء تثبيت %1؟\n\n%2",
                        "Désinstaller %1 ?\n\n%2",
                        "%1 verwijderen?\n\n%2",
                        "¿Desinstalar %1?\n\n%2",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "USER",
                .tr =
                    {
                        "PENGGUNA",
                        "المستخدم",
                        "UTILISATEUR",
                        "GEBRUIKER",
                        "USUARIO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "VALUE",
                .tr =
                    {
                        "NILAI",
                        "القيمة",
                        "VALEUR",
                        "WAARDE",
                        "VALOR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "VERSION",
                .tr =
                    {
                        "VERSI",
                        "الإصدار",
                        "VERSION",
                        "VERSIE",
                        "VERSIÓN",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "live",
                .tr =
                    {
                        "langsung",
                        "مباشر",
                        "en direct",
                        "live",
                        "en vivo",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "no package data",
                .tr =
                    {
                        "tidak ada data paket",
                        "لا توجد بيانات حزم",
                        "aucune donnée de paquet",
                        "geen pakketdata",
                        "sin datos de paquetes",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "no startup apps",
                .tr =
                    {
                        "tidak ada aplikasi startup",
                        "لا توجد تطبيقات بدء تشغيل",
                        "aucune application de démarrage",
                        "geen opstartprogramma’s",
                        "sin aplicaciones de inicio",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "unsupported package manager",
                .tr =
                    {
                        "manajer paket tidak didukung",
                        "مدير حزم غير مدعوم",
                        "gestionnaire de paquets non pris en charge",
                        "niet-ondersteunde pakketbeheerder",
                        "gestor de paquetes no admitido",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "%1 UPDATES AVAILABLE",
                .tr =
                    {
                        "%1 PEMBARUAN TERSEDIA",
                        "%1 تحديثات متاحة",
                        "%1 MISES À JOUR DISPONIBLES",
                        "%1 UPDATES BESCHIKBAAR",
                        "%1 ACTUALIZACIONES DISPONIBLES",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "%1 updates available",
                .tr =
                    {
                        "%1 pembaruan tersedia",
                        "%1 تحديثات متاحة",
                        "%1 mises à jour disponibles",
                        "%1 updates beschikbaar",
                        "%1 actualizaciones disponibles",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "AVAILABLE",
                .tr =
                    {
                        "TERSEDIA",
                        "متاح",
                        "DISPONIBLE",
                        "BESCHIKBAAR",
                        "DISPONIBLE",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "CHECK UPDATES",
                .tr =
                    {
                        "PERIKSA PEMBARUAN",
                        "التحقق من التحديثات",
                        "VÉRIFIER LES MISES À JOUR",
                        "CONTROLEREN OP UPDATES",
                        "BUSCAR ACTUALIZACIONES",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "CHECKING UPDATES…",
                .tr =
                    {
                        "MEMERIKSA PEMBARUAN…",
                        "جارٍ التحقق من التحديثات…",
                        "VÉRIFICATION DES MISES À JOUR…",
                        "UPDATES CONTROLEREN…",
                        "BUSCANDO ACTUALIZACIONES…",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Checking for updates…",
                .tr =
                    {
                        "Memeriksa pembaruan…",
                        "جارٍ التحقق من التحديثات…",
                        "Vérification des mises à jour…",
                        "Controleren op updates…",
                        "Buscando actualizaciones…",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "HIDE",
                .tr =
                    {
                        "SEMBUNYIKAN",
                        "إخفاء",
                        "MASQUER",
                        "VERBERGEN",
                        "OCULTAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "INSTALLED",
                .tr =
                    {
                        "TERPASANG",
                        "المثبّت",
                        "INSTALLÉ",
                        "GEÏNSTALLEERD",
                        "INSTALADO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "MINIMIZE",
                .tr =
                    {
                        "MINIMALKAN",
                        "تصغير",
                        "RÉDUIRE",
                        "MINIMALISEREN",
                        "MINIMIZAR",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "SELECT ALL",
                .tr =
                    {
                        "PILIH SEMUA",
                        "تحديد الكل",
                        "TOUT SÉLECTIONNER",
                        "ALLES SELECTEREN",
                        "SELECCIONAR TODO",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "SOFTWARE UPDATES",
                .tr =
                    {
                        "PEMBARUAN PERANGKAT LUNAK",
                        "تحديثات البرامج",
                        "MISES À JOUR LOGICIELLES",
                        "SOFTWARE-UPDATES",
                        "ACTUALIZACIONES DE SOFTWARE",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "System is up to date",
                .tr =
                    {
                        "Sistem sudah terbaru",
                        "النظام محدّث",
                        "Le système est à jour",
                        "Systeem is bijgewerkt",
                        "El sistema está al día",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "UP TO DATE",
                .tr =
                    {
                        "TERBARU",
                        "محدّث",
                        "À JOUR",
                        "BIJGEWERKT",
                        "AL DÍA",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "UPDATE CHECK FAILED",
                .tr =
                    {
                        "PEMERIKSAAN PEMBARUAN GAGAL",
                        "فشل التحقق من التحديثات",
                        "ÉCHEC DE LA VÉRIFICATION DES MISES À JOUR",
                        "CONTROLE OP UPDATES MISLUKT",
                        "FALLÓ LA BÚSQUEDA DE ACTUALIZACIONES",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "UPDATE SELECTED",
                .tr =
                    {
                        "PERBARUI TERPILIH",
                        "تحديث المحدد",
                        "METTRE À JOUR LA SÉLECTION",
                        "GESELECTEERDE BIJWERKEN",
                        "ACTUALIZAR SELECCIONADOS",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "UPGRADE SYSTEM",
                .tr =
                    {
                        "PERBARUI SISTEM",
                        "ترقية النظام",
                        "METTRE À NIVEAU LE SYSTÈME",
                        "SYSTEEM UPGRADEN",
                        "ACTUALIZAR EL SISTEMA",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "UPDATING…",
                .tr =
                    {
                        "MEMPERBARUI…",
                        "جارٍ التحديث…",
                        "MISE À JOUR…",
                        "BIJWERKEN…",
                        "ACTUALIZANDO…",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Running full system upgrade…",
                .tr =
                    {
                        "Menjalankan pembaruan sistem penuh…",
                        "جارٍ تشغيل ترقية شاملة للنظام…",
                        "Mise à niveau complète du système…",
                        "Volledige systeemupgrade uitvoeren…",
                        "Ejecutando actualización completa del sistema…",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "full system upgrade",
                .tr =
                    {
                        "pembaruan sistem penuh",
                        "ترقية شاملة للنظام",
                        "mise à niveau complète du système",
                        "volledige systeemupgrade",
                        "actualización completa del sistema",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Update check failed",
                .tr =
                    {
                        "Pemeriksaan pembaruan gagal",
                        "فشل التحقق من التحديثات",
                        "Échec de la vérification des mises à jour",
                        "Controleren op updates mislukt",
                        "Falló la búsqueda de actualizaciones",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Update failed",
                .tr =
                    {
                        "Pembaruan gagal",
                        "فشل التحديث",
                        "Échec de la mise à jour",
                        "Bijwerken mislukt",
                        "Falló la actualización",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Updates applied",
                .tr =
                    {
                        "Pembaruan diterapkan",
                        "تم تطبيق التحديثات",
                        "Mises à jour appliquées",
                        "Updates toegepast",
                        "Actualizaciones aplicadas",
                    },
            },
            Entry{
                .context = "tauriel::AppsPage",
                .source = "Updating %1 packages…",
                .tr =
                    {
                        "Memperbarui %1 paket…",
                        "جارٍ تحديث %1 حزمة…",
                        "Mise à jour de %1 paquets…",
                        "%1 pakketten bijwerken…",
                        "Actualizando %1 paquetes…",
                    },
            },
            Entry{
                .context = "tauriel::Dashboard",
                .source = "APPS",
                .tr =
                    {
                        "APLIKASI",
                        "التطبيقات",
                        "APPS",
                        "APPS",
                        "APPS",
                    },
            },
            Entry{
                .context = "tauriel::Dashboard",
                .source = "DASHBOARD",
                .tr =
                    {
                        "DASBOR",
                        "لوحة القيادة",
                        "TABLEAU DE BORD",
                        "DASHBOARD",
                        "PANEL",
                    },
            },
            Entry{
                .context = "tauriel::Dashboard",
                .source = "SETTINGS",
                .tr =
                    {
                        "PENGATURAN",
                        "الإعدادات",
                        "PARAMÈTRES",
                        "INSTELLINGEN",
                        "CONFIGURACIÓN",
                    },
            },
            Entry{
                .context = "tauriel::Dashboard",
                .source = "UP %1\nkernel %2",
                .tr =
                    {
                        "UP %1\nkernel %2",
                        "UP %1\nنواة %2",
                        "UP %1\nnoyau %2",
                        "UP %1\nkernel %2",
                        "UP %1\nnúcleo %2",
                    },
            },
            Entry{
                .context = "tauriel::Dashboard",
                .source = "WINDOW TOO SMALL",
                .tr =
                    {
                        "JENDELA TERLALU KECIL",
                        "النافذة صغيرة جداً",
                        "FENÊTRE TROP PETITE",
                        "VENSTER TE KLEIN",
                        "VENTANA DEMASIADO PEQUEÑA",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "(not available)",
                .tr =
                    {
                        "(tidak tersedia)",
                        "(غير متوفر)",
                        "(indisponible)",
                        "(niet beschikbaar)",
                        "(no disponible)",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "/ · root filesystem",
                .tr =
                    {
                        "/ · sistem berkas root",
                        "/ · نظام الملفات الجذري",
                        "/ · système de fichiers racine",
                        "/ · rootbestandssysteem",
                        "/ · sistema de archivos raíz",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "ARCHITECTURE",
                .tr =
                    {
                        "ARSITEKTUR",
                        "البنية",
                        "ARCHITECTURE",
                        "ARCHITECTUUR",
                        "ARQUITECTURA",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Arch",
                .tr =
                    {
                        "Arsitektur",
                        "البنية",
                        "Arch",
                        "Arch",
                        "Arq.",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "AVG",
                .tr =
                    {
                        "RATA-RATA",
                        "المتوسط",
                        "MOY.",
                        "GEM.",
                        "PROM.",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "BUS",
                .tr =
                    {
                        "BUS",
                        "BUS",
                        "BUS",
                        "BUS",
                        "BUS",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Buffers",
                .tr =
                    {
                        "Buffer",
                        "Buffers",
                        "Tampons",
                        "Buffers",
                        "Buffers",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "CLOCK",
                .tr =
                    {
                        "CLOCK",
                        "CLOCK",
                        "CLOCK",
                        "CLOCK",
                        "CLOCK",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "CLOSE",
                .tr =
                    {
                        "TUTUP",
                        "إغلاق",
                        "FERMER",
                        "SLUITEN",
                        "CERRAR",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "CORE",
                .tr =
                    {
                        "INTI",
                        "النواة",
                        "CŒUR",
                        "KERN",
                        "NÚCLEO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "CORE %1",
                .tr =
                    {
                        "INTI %1",
                        "النواة %1",
                        "CŒUR %1",
                        "KERN %1",
                        "NÚCLEO %1",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "CPU",
                .tr =
                    {
                        "CPU",
                        "CPU",
                        "CPU",
                        "CPU",
                        "CPU",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "CPU usage over time",
                .tr =
                    {
                        "Penggunaan CPU dari waktu ke waktu",
                        "استخدام المعالج بمرور الوقت",
                        "Utilisation du CPU dans le temps",
                        "CPU-gebruik in de tijd",
                        "Uso de la CPU a lo largo del tiempo",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Cached",
                .tr =
                    {
                        "Cache",
                        "مخزَّن مؤقتًا",
                        "Cache",
                        "Cache",
                        "Caché",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "DETAIL",
                .tr =
                    {
                        "DETAIL",
                        "التفاصيل",
                        "DÉTAIL",
                        "DETAIL",
                        "DETALLE",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "DEVICE ID",
                .tr =
                    {
                        "ID PERANGKAT",
                        "معرّف الجهاز",
                        "ID PÉRIPHÉRIQUE",
                        "APPARAAT-ID",
                        "ID DISPOSITIVO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "DISK",
                .tr =
                    {
                        "DISK",
                        "القرص",
                        "DISQUE",
                        "SCHIJF",
                        "DISCO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "DRIVER",
                .tr =
                    {
                        "DRAIVER",
                        "التعريف",
                        "PILOTE",
                        "STUURPROGRAMMA",
                        "CONTROLADOR",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "DUPLEX",
                .tr =
                    {
                        "DUPLEX",
                        "ثنائي الاتجاه",
                        "DUPLEX",
                        "DUPLEX",
                        "DÚPLEX",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Distro",
                .tr =
                    {
                        "Distro",
                        "التوزيعة",
                        "Distribution",
                        "Distro",
                        "Distribución",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Download",
                .tr =
                    {
                        "Unduh",
                        "تنزيل",
                        "Téléchargement",
                        "Download",
                        "Descarga",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "FIELD",
                .tr =
                    {
                        "FIELD",
                        "الحقل",
                        "CHAMP",
                        "VELD",
                        "CAMPO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "FREQUENCY",
                .tr =
                    {
                        "FREKUENSI",
                        "التردد",
                        "FRÉQUENCE",
                        "FREQUENTIE",
                        "FRECUENCIA",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Free",
                .tr =
                    {
                        "Bebas",
                        "حر",
                        "Libre",
                        "Vrij",
                        "Libre",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Free GB",
                .tr =
                    {
                        "Bebas GB",
                        "حر GB",
                        "Libre Go",
                        "Vrij GB",
                        "Libre GB",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Freq",
                .tr =
                    {
                        "Freq",
                        "التكرار",
                        "Fréquence",
                        "Freq",
                        "Frec.",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "GPU",
                .tr =
                    {
                        "GPU",
                        "GPU",
                        "GPU",
                        "GPU",
                        "GPU",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "GTT",
                .tr =
                    {
                        "GTT",
                        "GTT",
                        "GTT",
                        "GTT",
                        "GTT",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "INTERFACE",
                .tr =
                    {
                        "ANTARMUKA",
                        "الواجهة",
                        "INTERFACE",
                        "INTERFACE",
                        "INTERFAZ",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Kernel",
                .tr =
                    {
                        "Kernel",
                        "النواة",
                        "Noyau",
                        "Kernel",
                        "Núcleo",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "LOAD (1M/5M/15M)",
                .tr =
                    {
                        "BEBAN (1M/5M/15M)",
                        "الحِمل (1M/5M/15M)",
                        "CHARGE (1M/5M/15M)",
                        "BELASTING (1M/5M/15M)",
                        "CARGA (1M/5M/15M)",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "MAC",
                .tr =
                    {
                        "MAC",
                        "MAC",
                        "MAC",
                        "MAC",
                        "MAC",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "MAX FREQUENCY",
                .tr =
                    {
                        "FREKUENSI MAKS",
                        "أقصى تردد",
                        "FRÉQUENCE MAX",
                        "MAX. FREQUENTIE",
                        "FRECUENCIA MÁX.",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "MEMORY",
                .tr =
                    {
                        "MEMORI",
                        "الذاكرة",
                        "MÉMOIRE",
                        "GEHEUGEN",
                        "MEMORIA",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "MODEL",
                .tr =
                    {
                        "MODEL",
                        "الطراز",
                        "MODÈLE",
                        "MODEL",
                        "MODELO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "MTU",
                .tr =
                    {
                        "MTU",
                        "MTU",
                        "MTU",
                        "MTU",
                        "MTU",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Memory",
                .tr =
                    {
                        "Memori",
                        "الذاكرة",
                        "Mémoire",
                        "Geheugen",
                        "Memoria",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Network I/O",
                .tr =
                    {
                        "I/O Jaringan",
                        "I/O الشبكة",
                        "E/S réseau",
                        "Netwerk-I/O",
                        "E/S de red",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "NOW",
                .tr =
                    {
                        "SEKARANG",
                        "الآن",
                        "MAINTENANT",
                        "NU",
                        "AHORA",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "OPERSTATE",
                .tr =
                    {
                        "OPERSTATE",
                        "حالة التشغيل",
                        "ÉTAT D'EXPLOITATION",
                        "OPERSTATE",
                        "ESTADO DE FUNCIONAMIENTO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Packages",
                .tr =
                    {
                        "Paket",
                        "الحزم",
                        "Paquets",
                        "Pakketten",
                        "Paquetes",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "PEAK",
                .tr =
                    {
                        "PUNCAK",
                        "الذروة",
                        "MAX",
                        "PIEK",
                        "PICO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Resources",
                .tr =
                    {
                        "Sumber Daya",
                        "الموارد",
                        "Ressources",
                        "Bronnen",
                        "Recursos",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "SPEED",
                .tr =
                    {
                        "KECEPATAN",
                        "السرعة",
                        "VITESSE",
                        "SNELHEID",
                        "VELOCIDAD",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "STATE",
                .tr =
                    {
                        "STATUS",
                        "الحالة",
                        "ÉTAT",
                        "STATUS",
                        "ESTADO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Shell",
                .tr =
                    {
                        "Shell",
                        "الصدفة",
                        "Shell",
                        "Shell",
                        "Shell",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Storage",
                .tr =
                    {
                        "Penyimpanan",
                        "التخزين",
                        "Stockage",
                        "Opslag",
                        "Almacenamiento",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Swap",
                .tr =
                    {
                        "Swap",
                        "Swap",
                        "Swap",
                        "Swap",
                        "Swap",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "System",
                .tr =
                    {
                        "Sistem",
                        "النظام",
                        "Système",
                        "Systeem",
                        "Sistema",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "System Activity",
                .tr =
                    {
                        "Aktivitas Sistem",
                        "نشاط النظام",
                        "Activité système",
                        "Systeemactiviteit",
                        "Actividad del sistema",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "System Info",
                .tr =
                    {
                        "Info Sistem",
                        "معلومات النظام",
                        "Infos système",
                        "Systeeminfo",
                        "Información del sistema",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "TEMP",
                .tr =
                    {
                        "TEMP",
                        "TEMP",
                        "TEMP",
                        "TEMP",
                        "TEMP",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "TEMPERATURE",
                .tr =
                    {
                        "SUHU",
                        "درجة الحرارة",
                        "TEMPÉRATURE",
                        "TEMPERATUUR",
                        "TEMPERATURA",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "THROTTLING",
                .tr =
                    {
                        "THROTTLING",
                        "التخميد",
                        "LIMITATION",
                        "THROTTLING",
                        "LIMITACIÓN",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "TYPE",
                .tr =
                    {
                        "JENIS",
                        "النوع",
                        "TYPE",
                        "TYPE",
                        "TIPO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Temp",
                .tr =
                    {
                        "Suhu",
                        "الحرارة",
                        "Température",
                        "Temp",
                        "Temp",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Throttle",
                .tr =
                    {
                        "Throttle",
                        "التخميد",
                        "Throttle",
                        "Throttle",
                        "Throttle",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Total GB",
                .tr =
                    {
                        "Total GB",
                        "إجمالي GB",
                        "Total Go",
                        "Totaal GB",
                        "Total GB",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Type",
                .tr =
                    {
                        "Jenis",
                        "النوع",
                        "Type",
                        "Type",
                        "Tipo",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "UPTIME",
                .tr =
                    {
                        "UPTIME",
                        "مدة التشغيل",
                        "DURÉE",
                        "UPTIME",
                        "TIEMPO ACTIVO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "USAGE",
                .tr =
                    {
                        "PEMAKAIAN",
                        "الاستخدام",
                        "UTILISATION",
                        "GEBRUIK",
                        "USO",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "UTIL",
                .tr =
                    {
                        "UTIL",
                        "UTIL",
                        "UTIL",
                        "UTIL",
                        "UTIL",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Upload",
                .tr =
                    {
                        "Unggah",
                        "رفع",
                        "Envoi",
                        "Upload",
                        "Subida",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Used",
                .tr =
                    {
                        "Terpakai",
                        "مستخدم",
                        "Utilisé",
                        "Gebruikt",
                        "Usado",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "Used GB",
                .tr =
                    {
                        "Terpakai GB",
                        "مستخدم GB",
                        "Utilisé Go",
                        "Gebruikt GB",
                        "Usado GB",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "VALUE",
                .tr =
                    {
                        "NILAI",
                        "القيمة",
                        "VALEUR",
                        "WAARDE",
                        "VALOR",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "VENDOR",
                .tr =
                    {
                        "Pembuat",
                        "المصنِّع",
                        "Fabricant",
                        "Fabrikant",
                        "Fabricante",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "VENDOR ID",
                .tr =
                    {
                        "ID VENDOR",
                        "معرّف المصنِّع",
                        "ID FABRICANT",
                        "FABRIKANT-ID",
                        "ID FABRICANTE",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "VRAM",
                .tr =
                    {
                        "VRAM",
                        "VRAM",
                        "VRAM",
                        "VRAM",
                        "VRAM",
                    },
            },
            Entry{
                .context = "tauriel::DashboardPage",
                .source = "live",
                .tr =
                    {
                        "langsung",
                        "مباشر",
                        "en direct",
                        "live",
                        "en vivo",
                    },
            },
            Entry{
                .context = "tauriel::SettingsPage",
                .source = "APPEARANCE",
                .tr =
                    {
                        "TAMPILAN",
                        "المظهر",
                        "APPARENCE",
                        "UITERLIJK",
                        "APARIENCIA",
                    },
            },
            Entry{
                .context = "tauriel::SettingsPage",
                .source = "LANGUAGE",
                .tr =
                    {
                        "BAHASA",
                        "اللغة",
                        "LANGUE",
                        "TAAL",
                        "IDIOMA",
                    },
            },
            Entry{
                .context = "tauriel::SettingsPage",
                .source = "interface language",
                .tr =
                    {
                        "bahasa antarmuka",
                        "لغة الواجهة",
                        "langue de l'interface",
                        "interfacetaal",
                        "idioma de la interfaz",
                    },
            },
            Entry{
                .context = "tauriel::SettingsPage",
                .source = "ABOUT",
                .tr =
                    {
                        "tentang",
                        "حول",
                        "à propos",
                        "over",
                        "acerca de",
                    },
            },
            Entry{
                .context = "tauriel::SettingsPage",
                .source = "Linux system optimizer dashboard",
                .tr =
                    {
                        "dasbor pengoptimal sistem Linux",
                        "لوحة تحكم محسّنة لنظام لينكس",
                        "tableau de bord d'optimisation du système Linux",
                        "dashboard voor systeemoptimalisatie van Linux",
                        "panel de optimización del sistema Linux",
                    },
            },
            Entry{
                .context = "tauriel::SettingsPage",
                .source = "Qt %1 · MIT License",
                .tr =
                    {
                        "Qt %1 · Lisensi MIT",
                        "Qt %1 · رخصة MIT",
                        "Qt %1 · licence MIT",
                        "Qt %1 · MIT-licentie",
                        "Qt %1 · licencia MIT",
                    },
            },
};

// Kept separate from kTable: clang-format re-wraps the whole table once
// a single declaration holds more than 127 multi-line entries.
constexpr std::array kTableExtra = {
    Entry{
        .context = "tauriel::Dashboard",
        .source = "CLEANER",
        .tr =
            {
                "PEMBERSIH",
                "المنظف",
                "NETTOYEUR",
                "OPSCHONER",
                "LIMPIADOR",
            },
    },
    Entry{
        .context = "tauriel::Dashboard",
        .source = "STORAGE",
        .tr =
            {
                "PENYIMPANAN",
                "التخزين",
                "STOCKAGE",
                "OPSLAG",
                "ALMACENAMIENTO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "ALL MOUNTED FILESYSTEMS",
        .tr =
            {
                "SEMUA SISTEM BERKAS TERPASANG",
                "جميع أنظمة الملفات المثبتة",
                "TOUS LES SYSTÈMES DE FICHIERS MONTÉS",
                "ALLE AANGEKOPPELDE BESTANDSSYSTEMEN",
                "TODOS LOS SISTEMAS DE ARCHIVOS MONTADOS",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "kernel mount table",
        .tr =
            {
                "TABEL MOUNT KERNEL",
                "جدول تثبيت النواة",
                "TABLE DE MONTAGE DU NOYAU",
                "MOUNTTABEL VAN DE KERNEL",
                "TABLA DE MONTAJE DEL KERNEL",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "DEVICE",
        .tr =
            {
                "PERANGKAT",
                "الجهاز",
                "PÉRIPHÉRIQUE",
                "APPARAAT",
                "DISPOSITIVO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "MOUNT POINT",
        .tr =
            {
                "TITIK MOUNT",
                "نقطة التثبيت",
                "POINT DE MONTAGE",
                "MOUNTPUNT",
                "PUNTO DE MONTAJE",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "TYPE",
        .tr =
            {
                "JENIS",
                "النوع",
                "TYPE",
                "TYPE",
                "TIPO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "SIZE",
        .tr =
            {
                "UKURAN",
                "الحجم",
                "TAILLE",
                "GROOTTE",
                "TAMAÑO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "USED",
        .tr =
            {
                "TERPAKAI",
                "المستخدم",
                "UTILISÉ",
                "GEBRUIKT",
                "USADO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "READ",
        .tr =
            {
                "BACA",
                "قراءة",
                "LECTURE",
                "LEZEN",
                "LECTURA",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "WRITE",
        .tr =
            {
                "TULIS",
                "كتابة",
                "ÉCRITURE",
                "SCHRIJVEN",
                "ESCRITURA",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "LARGEST DIRECTORIES",
        .tr =
            {
                "DIREKTORI TERBESAR",
                "أكبر المجلدات",
                "PLUS GRANDS DOSSIERS",
                "GROOTSTE MAPS",
                "DIRECTORIOS MÁS GRANDES",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "folder size scanner",
        .tr =
            {
                "PEMINDAI UKURAN FOLDER",
                "ماسح أحجام المجلدات",
                "ANALYSEUR DE TAILLE DE DOSSIER",
                "MAPGROOTTE-SCANNER",
                "ANALIZADOR DE TAMAÑO DE CARPETA",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "SCAN",
        .tr =
            {
                "PINDAI",
                "فحص",
                "ANALYSER",
                "SCANNEN",
                "ANALIZAR",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "CANCEL",
        .tr =
            {
                "BATAL",
                "إلغاء",
                "ANNULER",
                "ANNULEREN",
                "CANCELAR",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "folder to scan",
        .tr =
            {
                "FOLDER UNTUK DIPINDAI",
                "المجلد المراد فحصه",
                "DOSSIER À ANALYSER",
                "MAP OM TE SCANNEN",
                "CARPETA A ANALIZAR",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "DIRECTORY",
        .tr =
            {
                "DIREKTORI",
                "المجلد",
                "DOSSIER",
                "MAP",
                "DIRECTORIO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "FILES",
        .tr =
            {
                "BERKAS",
                "الملفات",
                "FICHIERS",
                "BESTANDEN",
                "ARCHIVOS",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "scanning…",
        .tr =
            {
                "memindai…",
                "جارٍ الفحص…",
                "analyse…",
                "scannen…",
                "analizando…",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "scan cancelled",
        .tr =
            {
                "pemindaian dibatalkan",
                "تم إلغاء الفحص",
                "analyse annulée",
                "scan geannuleerd",
                "análisis cancelado",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "%1 directories · %2 files · %3 skipped",
        .tr =
            {
                "%1 direktori · %2 berkas · %3 dilewati",
                "%1 مجلد · %2 ملف · %3 تم تخطيه",
                "%1 dossiers · %2 fichiers · %3 ignorés",
                "%1 mappen · %2 bestanden · %3 overgeslagen",
                "%1 directorios · %2 archivos · %3 omitidos",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "enter a folder path",
        .tr =
            {
                "masukkan jalur folder",
                "أدخل مسار المجلد",
                "saisissez un chemin de dossier",
                "voer een mappad in",
                "introduce una ruta de carpeta",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "DISK INFO",
        .tr =
            {
                "INFO DISK",
                "معلومات القرص",
                "INFOS DISQUE",
                "SCHIJFINFO",
                "INFO DEL DISCO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "sysfs drive details",
        .tr =
            {
                "detail drive sysfs",
                "تفاصيل القرص sysfs",
                "détails du disque sysfs",
                "sysfs-schijfdetails",
                "detalles del disco sysfs",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "DRIVER",
        .tr =
            {
                "DRAIVER",
                "التعريف",
                "PILOTE",
                "STUURPROGRAMMA",
                "CONTROLADOR",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "SERIAL",
        .tr =
            {
                "NOMOR SERI",
                "الرقم التسلسلي",
                "NUMÉRO DE SÉRIE",
                "SERIENUMMER",
                "NÚMERO DE SERIE",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "FIRMWARE",
        .tr =
            {
                "FIRMWARE",
                "البرنامج الثابت",
                "MICROLOGICIEL",
                "FIRMWARE",
                "FIRMWARE",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "STANDARD",
        .tr =
            {
                "STANDAR",
                "المعيار",
                "NORME",
                "STANDAARD",
                "ESTÁNDAR",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "FEATURES",
        .tr =
            {
                "FITUR",
                "الميزات",
                "FONCTIONNALITÉS",
                "FUNCTIES",
                "FUNCIONES",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "ROTATION",
        .tr =
            {
                "ROTASI",
                "معدل الدوران",
                "ROTATION",
                "ROTATIE",
                "ROTACIÓN",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "NAND",
        .tr =
            {
                "NAND",
                "NAND",
                "NAND",
                "NAND",
                "NAND",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "WEAR",
        .tr =
            {
                "PEMAKAIAN",
                "التآكل",
                "USURE",
                "SLIJTAGE",
                "DESGASTE",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "CRC ERROR",
        .tr =
            {
                "KESALAHAN CRC",
                "خطأ CRC",
                "ERREUR CRC",
                "CRC-FOUT",
                "ERROR CRC",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "GOOD",
        .tr =
            {
                "BAIK",
                "جيد",
                "BON",
                "GOED",
                "BUENO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "CAUTION",
        .tr =
            {
                "HATI-HATI",
                "تحذير",
                "ATTENTION",
                "LET OP",
                "PRECAUCIÓN",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "BAD",
        .tr =
            {
                "BURUK",
                "سيئ",
                "MAUVAIS",
                "SLECHT",
                "MALO",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "HEALTH",
        .tr =
            {
                "KESEHATAN",
                "الحالة الصحية",
                "SANTÉ",
                "GEZONDHEID",
                "SALUD",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "NOT AVAILABLE",
        .tr =
            {
                "TIDAK TERSEDIA",
                "غير متاح",
                "NON DISPONIBLE",
                "NIET BESCHIKBAAR",
                "NO DISPONIBLE",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "LEFT",
        .tr =
            {
                "TERSISA",
                "متبقي",
                "RESTANT",
                "RESTEREND",
                "RESTANTE",
            },
    },
    Entry{
        .context = "tauriel::StoragePage",
        .source = "NOT SUPPORTED",
        .tr =
            {
                "TIDAK DIDUKUNG",
                "غير مدعوم",
                "NON PRIS EN CHARGE",
                "NIET ONDERSTEUND",
                "NO COMPATIBLE",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "CONNECTION",
        .tr =
            {
                "KONEKSI",
                "الاتصال",
                "CONNEXION",
                "VERBINDING",
                "CONEXIÓN",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "CONNECTED",
        .tr =
            {
                "TERHUBUNG",
                "متصل",
                "CONNECTÉ",
                "VERBONDEN",
                "CONECTADO",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "DISCONNECTED",
        .tr =
            {
                "TERPUTUS",
                "غير متصل",
                "DÉCONNECTÉ",
                "VERBROKEN",
                "DESCONECTADO",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "IP ADDRESS",
        .tr =
            {
                "ALAMAT IP",
                "عنوان IP",
                "ADRESSE IP",
                "IP-ADRES",
                "DIRECCIÓN IP",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "RX TOTAL",
        .tr =
            {
                "TOTAL TERIMA",
                "إجمالي الاستقبال",
                "TOTAL REÇU",
                "TOTAAL ONTVANGEN",
                "TOTAL RECIBIDO",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "TX TOTAL",
        .tr =
            {
                "TOTAL KIRIM",
                "إجمالي الإرسال",
                "TOTAL ENVOYÉ",
                "TOTAAL VERZONDEN",
                "TOTAL ENVIADO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 copies",
        .tr =
            {
                "%1 salinan",
                "%1 نسخ",
                "%1 copies",
                "%1 kopieën",
                "%1 copias",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 copies · keep one · %2 reclaimable",
        .tr =
            {
                "%1 salinan · simpan satu · %2 dapat diklaim",
                "%1 نسخ · احتفظ بواحدة · %2 قابلة للاستعادة",
                "%1 copies · en garder une · %2 récupérables",
                "%1 kopieën · er één bewaren · %2 vrij te maken",
                "%1 copias · conservar una · %2 recuperables",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 days",
        .tr =
            {
                "%1 hari",
                "%1 أيام",
                "%1 jours",
                "%1 dagen",
                "%1 días",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 deleted",
        .tr =
            {
                "%1 dihapus",
                "تم حذف %1",
                "%1 supprimés",
                "%1 verwijderd",
                "%1 eliminados",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 entries",
        .tr =
            {
                "%1 entri",
                "%1 مدخلات",
                "%1 entrées",
                "%1 items",
                "%1 entradas",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 failed",
        .tr =
            {
                "%1 gagal",
                "فشل %1",
                "%1 échecs",
                "%1 mislukt",
                "%1 fallidos",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 files",
        .tr =
            {
                "%1 berkas",
                "%1 ملفات",
                "%1 fichiers",
                "%1 bestanden",
                "%1 archivos",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 found",
        .tr =
            {
                "%1 ditemukan",
                "تم العثور على %1",
                "%1 trouvés",
                "%1 gevonden",
                "%1 encontrados",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 items",
        .tr =
            {
                "%1 item",
                "%1 عنصر",
                "%1 éléments",
                "%1 items",
                "%1 elementos",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 partial",
        .tr =
            {
                "%1 sebagian",
                "%1 جزئي",
                "%1 partiels",
                "%1 gedeeltelijk",
                "%1 parciales",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 selected (%2)",
        .tr =
            {
                "%1 dipilih (%2)",
                "تم تحديد %1 (%2)",
                "%1 sélectionnés (%2)",
                "%1 geselecteerd (%2)",
                "%1 seleccionados (%2)",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1 skipped",
        .tr =
            {
                "%1 dilewati",
                "تم تخطي %1",
                "%1 ignorés",
                "%1 overgeslagen",
                "%1 omitidos",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "%1/%2 targets",
        .tr =
            {
                "%1/%2 target",
                "%1/%2 أهداف",
                "%1/%2 cibles",
                "%1/%2 doelen",
                "%1/%2 objetivos",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "+%1 more warnings",
        .tr =
            {
                "+%1 peringatan lainnya",
                "+%1 تحذيرات أخرى",
                "+%1 avertissements supplémentaires",
                "+%1 meer waarschuwingen",
                "+%1 advertencias más",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "ALL",
        .tr =
            {
                "SEMUA",
                "الكل",
                "TOUS",
                "ALLE",
                "TODO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "Application caches",
        .tr =
            {
                "Cache aplikasi",
                "ذاكرة تخزين التطبيقات المؤقتة",
                "Caches d’applications",
                "Applicatiecaches",
                "Cachés de aplicaciones",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "CACHE",
        .tr =
            {
                "CACHE",
                "التخزين المؤقت",
                "CACHE",
                "CACHE",
                "CACHÉ",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "CANCEL",
        .tr =
            {
                "BATAL",
                "إلغاء",
                "ANNULER",
                "ANNULEREN",
                "CANCELAR",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "CATEGORY",
        .tr =
            {
                "KATEGORI",
                "الفئة",
                "CATÉGORIE",
                "CATEGORIE",
                "CATEGORÍA",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "CLEANUP REPORT",
        .tr =
            {
                "LAPORAN PEMBERSIHAN",
                "تقرير التنظيف",
                "RAPPORT DE NETTOYAGE",
                "OPSCHONINGSRAPPORT",
                "INFORME DE LIMPIEZA",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "CLOSE",
        .tr =
            {
                "TUTUP",
                "إغلاق",
                "FERMER",
                "SLUITEN",
                "CERRAR",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "CUSTOM FOLDER",
        .tr =
            {
                "FOLDER KHUSUS",
                "مجلد مخصص",
                "DOSSIER PERSONNALISÉ",
                "AANGEPASTE MAP",
                "CARPETA PERSONALIZADA",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "DELETE %1 TARGETS (%2)",
        .tr =
            {
                "HAPUS %1 TARGET (%2)",
                "حذف %1 هدف (%2)",
                "SUPPRIMER %1 CIBLES (%2)",
                "%1 DOELWITTEN VERWIJDEREN (%2)",
                "ELIMINAR %1 OBJETIVOS (%2)",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "DELETE 1 TARGET (%1)",
        .tr =
            {
                "HAPUS 1 TARGET (%1)",
                "حذف هدف واحد (%1)",
                "SUPPRIMER 1 CIBLE (%1)",
                "1 DOELWIT VERWIJDEREN (%1)",
                "ELIMINAR 1 OBJETIVO (%1)",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "DELETED",
        .tr =
            {
                "DIHAPUS",
                "تم الحذف",
                "SUPPRIMÉ",
                "VERWIJDERD",
                "ELIMINADO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "DETAIL",
        .tr =
            {
                "DETAIL",
                "التفاصيل",
                "DÉTAIL",
                "DETAIL",
                "DETALLE",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "DUPES",
        .tr =
            {
                "DUPLIKAT",
                "مكرر",
                "DOUBLONS",
                "DUPLICATEN",
                "DUPLICADOS",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "DUPLICATES",
        .tr =
            {
                "DUPLIKAT",
                "ملفات مكررة",
                "DOUBLONS",
                "DUPLICATEN",
                "DUPLICADOS",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "FAILED",
        .tr =
            {
                "GAGAL",
                "فشل",
                "ÉCHEC",
                "MISLUKT",
                "FALLIDO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "FOUND ITEMS",
        .tr =
            {
                "ITEM DITEMUKAN",
                "العناصر التي تم العثور عليها",
                "ÉLÉMENTS TROUVÉS",
                "GEVONDEN ITEMS",
                "ELEMENTOS ENCONTRADOS",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "FREED",
        .tr =
            {
                "DIBEBASKAN",
                "المحرر",
                "LIBÉRÉ",
                "VRIJGEGEVEN",
                "LIBERADO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "ITEM",
        .tr =
            {
                "ITEM",
                "العنصر",
                "ÉLÉMENT",
                "ITEM",
                "ELEMENTO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "OLD FILES",
        .tr =
            {
                "BERKAS LAMA",
                "ملفات قديمة",
                "FICHIERS ANCIENS",
                "OUDERE BESTANDEN",
                "ARCHIVOS ANTIGUOS",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "OLD FOLDERS",
        .tr =
            {
                "FOLDER LAMA",
                "مجلدات قديمة",
                "DOSSIERS ANCIENS",
                "OUDERE MAPPEN",
                "CARPETAS ANTIGUAS",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "OUTCOME",
        .tr =
            {
                "HASIL",
                "النتيجة",
                "RÉSULTAT",
                "RESULTAAT",
                "RESULTADO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "PARTIAL",
        .tr =
            {
                "SEBAGIAN",
                "جزئي",
                "PARTIEL",
                "GEDEELTELIJK",
                "PARCIAL",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "REASON",
        .tr =
            {
                "ALASAN",
                "السبب",
                "RAISON",
                "REDEN",
                "MOTIVO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "REVIEW & CLEAN",
        .tr =
            {
                "TINJAU & BERSIHKAN",
                "مراجعة وتنظيف",
                "VÉRIFIER ET NETTOYER",
                "BEKIJKEN EN OPSCHONEN",
                "REVISAR Y LIMPIAR",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "SCAN",
        .tr =
            {
                "PINDAI",
                "فحص",
                "ANALYSER",
                "SCANNEN",
                "ANALIZAR",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "SCAN AGAIN",
        .tr =
            {
                "PINDAI LAGI",
                "فحص مرة أخرى",
                "ANALYSER À NOUVEAU",
                "OPNIEUW SCANNEN",
                "ANALIZAR DE NUEVO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "SIZE",
        .tr =
            {
                "UKURAN",
                "الحجم",
                "TAILLE",
                "GROOTTE",
                "TAMAÑO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "SKIPPED",
        .tr =
            {
                "DILEWATI",
                "تم التخطي",
                "IGNORÉ",
                "OVERGESLAGEN",
                "OMITIDO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "SYSTEM CLEANER",
        .tr =
            {
                "PEMBERSIH SISTEM",
                "منظف النظام",
                "NETTOYEUR SYSTÈME",
                "SYSTEEMOPSCHONER",
                "LIMPIADOR DEL SISTEMA",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "Scan custom folder",
        .tr =
            {
                "Pindai folder khusus",
                "فحص مجلد مخصص",
                "Analyser un dossier personnalisé",
                "Aangepaste map scannen",
                "Analizar carpeta personalizada",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "Some targets were not fully deleted.",
        .tr =
            {
                "Beberapa target tidak sepenuhnya dihapus.",
                "لم يتم حذف بعض الأهداف بالكامل.",
                "Certaines cibles n’ont pas été entièrement supprimées.",
                "Sommige doelwitten zijn niet volledig verwijderd.",
                "Algunos objetivos no se eliminaron por completo.",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "TARGET",
        .tr =
            {
                "TARGET",
                "الهدف",
                "CIBLE",
                "DOELWIT",
                "OBJETIVO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "TRASH",
        .tr =
            {
                "SAMPAH",
                "المهملات",
                "CORBEILLE",
                "PRULLENBAK",
                "PAPELERA",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "Trash",
        .tr =
            {
                "Sampah",
                "المهملات",
                "Corbeille",
                "Prullenbak",
                "Papelera",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "USER LOCATIONS",
        .tr =
            {
                "LOKASI PENGGUNA",
                "مواقع المستخدم",
                "EMPLACEMENTS UTILISATEUR",
                "GEBRUIKERSLOCATIES",
                "UBICACIONES DEL USUARIO",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "choose at least one location",
        .tr =
            {
                "pilih setidaknya satu lokasi",
                "اختر موقعاً واحداً على الأقل",
                "choisissez au moins un emplacement",
                "kies minstens één locatie",
                "elige al menos una ubicación",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "choose locations and scan",
        .tr =
            {
                "pilih lokasi lalu pindai",
                "اختر المواقع ثم افحص",
                "choisissez les emplacements puis analysez",
                "kies locaties en scan",
                "elige ubicaciones y analiza",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "cleaning…",
        .tr =
            {
                "membersihkan…",
                "جارٍ التنظيف…",
                "nettoyage…",
                "opschonen…",
                "limpiando…",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "cleanup cancelled",
        .tr =
            {
                "pembersihan dibatalkan",
                "تم إلغاء التنظيف",
                "nettoyage annulé",
                "opschonen geannuleerd",
                "limpieza cancelada",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "days",
        .tr =
            {
                "hari",
                "أيام",
                "jours",
                "dagen",
                "días",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "dir · %1 files",
        .tr =
            {
                "dir · %1 berkas",
                "مجلد · %1 ملفات",
                "dossier · %1 fichiers",
                "map · %1 bestanden",
                "carpeta · %1 archivos",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "directory · %1 · %2 files",
        .tr =
            {
                "direktori · %1 · %2 berkas",
                "مجلد · %1 · %2 ملفات",
                "dossier · %1 · %2 fichiers",
                "map · %1 · %2 bestanden",
                "carpeta · %1 · %2 archivos",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "elapsed %1s",
        .tr =
            {
                "berlalu %1 dtk",
                "مضى %1 ث",
                "écoulé %1 s",
                "verstreken %1 s",
                "transcurrido %1 s",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "enter a folder path",
        .tr =
            {
                "masukkan jalur folder",
                "أدخل مسار المجلد",
                "saisissez un chemin de dossier",
                "voer een mappad in",
                "introduce una ruta de carpeta",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "entry",
        .tr =
            {
                "entri",
                "عنصر",
                "entrée",
                "item",
                "entrada",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "explicit folder scan",
        .tr =
            {
                "pemindaian folder eksplisit",
                "فحص مجلد صريح",
                "analyse de dossier explicite",
                "expliciete mapscan",
                "análisis de carpeta explícito",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "file",
        .tr =
            {
                "berkas",
                "ملف",
                "fichier",
                "bestand",
                "archivo",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "file · %1",
        .tr =
            {
                "berkas · %1",
                "ملف · %1",
                "fichier · %1",
                "bestand · %1",
                "archivo · %1",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "filter",
        .tr =
            {
                "filter",
                "تصفية",
                "filtre",
                "filter",
                "filtro",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "folder to scan",
        .tr =
            {
                "FOLDER UNTUK DIPINDAI",
                "المجلد المراد فحصه",
                "DOSSIER À ANALYSER",
                "MAP OM TE SCANNEN",
                "CARPETA A ANALIZAR",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "freed %1",
        .tr =
            {
                "membebaskan %1",
                "تم تحرير %1",
                "libéré %1",
                "%1 vrijgegeven",
                "liberados %1",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "info: %1",
        .tr =
            {
                "info: %1",
                "معلومات: %1",
                "infos : %1",
                "info: %1",
                "info: %1",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "log warning: %1",
        .tr =
            {
                "peringatan log: %1",
                "تحذير السجل: %1",
                "avertissement du journal : %1",
                "logwaarschuwing: %1",
                "advertencia del registro: %1",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "missing trash info",
        .tr =
            {
                "info sampah tidak ada",
                "معلومات المهملات مفقودة",
                "infos de corbeille manquantes",
                "prullenbakinfo ontbreekt",
                "falta información de la papelera",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "mode",
        .tr =
            {
                "mode",
                "الوضع",
                "mode",
                "modus",
                "modo",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "none selected",
        .tr =
            {
                "tidak ada yang dipilih",
                "لم يتم تحديد شيء",
                "aucune sélection",
                "niets geselecteerd",
                "nada seleccionado",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "older than",
        .tr =
            {
                "lebih lama dari",
                "أقدم من",
                "plus anciens que",
                "ouder dan",
                "más antiguos que",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "path",
        .tr =
            {
                "jalur",
                "المسار",
                "chemin",
                "pad",
                "ruta",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "scan cancelled",
        .tr =
            {
                "pemindaian dibatalkan",
                "تم إلغاء الفحص",
                "analyse annulée",
                "scan geannuleerd",
                "análisis cancelado",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "scan review",
        .tr =
            {
                "tinjauan pemindaian",
                "مراجعة الفحص",
                "revue de l’analyse",
                "scanoverzicht",
                "revisión del análisis",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "scanning…",
        .tr =
            {
                "memindai…",
                "جارٍ الفحص…",
                "analyse…",
                "scannen…",
                "analizando…",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "select all",
        .tr =
            {
                "pilih semua",
                "تحديد الكل",
                "tout sélectionner",
                "alles selecteren",
                "seleccionar todo",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "trash entry · %1",
        .tr =
            {
                "entri sampah · %1",
                "عنصر المهملات · %1",
                "entrée de corbeille · %1",
                "prullenbakitem · %1",
                "entrada de papelera · %1",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "user-only locations",
        .tr =
            {
                "lokasi khusus pengguna",
                "مواقع المستخدم فقط",
                "emplacements utilisateur uniquement",
                "alleen gebruikerslocaties",
                "ubicaciones solo del usuario",
            },
    },
    Entry{
        .context = "tauriel::CleanerPage",
        .source = "warnings: %1",
        .tr =
            {
                "peringatan: %1",
                "تحذيرات: %1",
                "avertissements : %1",
                "waarschuwingen: %1",
                "advertencias: %1",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Power",
        .tr =
            {
                "Daya",
                "الطاقة",
                "Énergie",
                "Energie",
                "Energía",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "battery & dc in",
        .tr =
            {
                "baterai & dc in",
                "البطارية ومدخل التيار المستمر",
                "batterie & entrée cc",
                "batterij & gelijkstroomingang",
                "batería & entrada cc",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Battery",
        .tr =
            {
                "Baterai",
                "البطارية",
                "Batterie",
                "Batterij",
                "Batería",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "DC IN",
        .tr =
            {
                "DC IN",
                "دخل التيار المستمر",
                "ENTRÉE CC",
                "GELIJKSTROOMINGANG",
                "ENTRADA CC",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "No battery detected",
        .tr =
            {
                "Tidak ada baterai terdeteksi",
                "لم يتم العثور على بطارية",
                "Aucune batterie détectée",
                "Geen batterij gedetecteerd",
                "No se detectó batería",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "No DC input detected",
        .tr =
            {
                "Tidak ada input DC terdeteksi",
                "لم يتم العثور على دخل تيار مستمر",
                "Aucune entrée CC détectée",
                "Geen gelijkstroomingang gedetecteerd",
                "No se detectó entrada CC",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Online",
        .tr =
            {
                "Aktif",
                "متصل",
                "En ligne",
                "Online",
                "En línea",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Offline",
        .tr =
            {
                "Tidak aktif",
                "غير متصل",
                "Hors ligne",
                "Offline",
                "Desconectado",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Charging",
        .tr =
            {
                "Mengisi",
                "قيد الشحن",
                "En charge",
                "Opladen",
                "Cargando",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Discharging",
        .tr =
            {
                "Mengosongkan",
                "قيد التفريغ",
                "Décharge",
                "Ontladen",
                "Descargando",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Full",
        .tr =
            {
                "Penuh",
                "ممتلئة",
                "Pleine",
                "Vol",
                "Llena",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Not charging",
        .tr =
            {
                "Tidak mengisi",
                "لا يشحن",
                "Ne charge pas",
                "Laadt niet",
                "Sin carga",
            },
    },
    Entry{
        .context = "tauriel::DashboardPage",
        .source = "Unknown",
        .tr =
            {
                "Tidak diketahui",
                "غير معروف",
                "Inconnu",
                "Onbekend",
                "Desconocido",
            },
    },
};

constexpr bool TableRowsWellFormed(const auto& table) {
  for (const Entry& entry : table) {
    if (entry.context == nullptr || entry.source == nullptr) {
      return false;
    }
    for (const char* translation : entry.tr) {
      if (translation == nullptr) {
        return false;
      }
    }
  }
  return true;
}

constexpr std::uint64_t HashText(const char* text) {
  std::uint64_t hash = 14695981039346656037ULL;
  while (*text != '\0') {
    hash ^= static_cast<unsigned char>(*text);
    hash *= 1099511628211ULL;
    ++text;
  }
  return hash;
}

template <std::size_t N>
constexpr std::array<std::uint64_t, N> HashField(
    const std::array<Entry, N>& table, bool use_context) {
  std::array<std::uint64_t, N> hashes{};
  for (std::size_t i = 0; i < N; ++i) {
    hashes[i] = HashText(use_context ? table[i].context : table[i].source);
  }
  return hashes;
}

constexpr bool SameText(const char* left, const char* right) {
  while (*left != '\0' && *left == *right) {
    ++left;
    ++right;
  }
  return *left == *right;
}

constexpr bool DuplicateRow(const Entry& left, const Entry& right,
                            std::uint64_t left_context_hash,
                            std::uint64_t left_source_hash,
                            std::uint64_t right_context_hash,
                            std::uint64_t right_source_hash) {
  return left_context_hash == right_context_hash &&
         left_source_hash == right_source_hash &&
         SameText(left.context, right.context) &&
         SameText(left.source, right.source);
}

template <std::size_t N>
constexpr bool AllRowsUnique(const std::array<Entry, N>& table) {
  const auto kContextHashes = HashField(table, true);
  const auto kSourceHashes = HashField(table, false);
  for (std::size_t i = 0; i < N; ++i) {
    for (std::size_t j = i + 1; j < N; ++j) {
      if (DuplicateRow(table[i], table[j], kContextHashes[i], kSourceHashes[i],
                       kContextHashes[j], kSourceHashes[j])) {
        return false;
      }
    }
  }
  return true;
}

template <std::size_t N, std::size_t M>
constexpr bool NoRowsAcross(const std::array<Entry, N>& first,
                            const std::array<Entry, M>& second) {
  const auto kFirstContexts = HashField(first, true);
  const auto kFirstSources = HashField(first, false);
  const auto kSecondContexts = HashField(second, true);
  const auto kSecondSources = HashField(second, false);
  for (std::size_t i = 0; i < N; ++i) {
    for (std::size_t j = 0; j < M; ++j) {
      if (DuplicateRow(first[i], second[j], kFirstContexts[i], kFirstSources[i],
                       kSecondContexts[j], kSecondSources[j])) {
        return false;
      }
    }
  }
  return true;
}

static_assert(TableRowsWellFormed(kTable),
              "translation table row has a null field");
static_assert(TableRowsWellFormed(kTableExtra),
              "extra translation table row has a null field");
static_assert(AllRowsUnique(kTable), "duplicate translation row in kTable");
static_assert(AllRowsUnique(kTableExtra),
              "duplicate translation row in kTableExtra");
static_assert(NoRowsAcross(kTable, kTableExtra),
              "translation row duplicated across kTable and kTableExtra");

int LangIndex(const QString& code) {
  static constexpr std::array kCodes{
      "id", "ar", "fr", "nl", "es",
  };
  for (std::size_t i = 0; i < kCodes.size(); ++i) {
    if (code == QLatin1StringView(kCodes[i])) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

}  // namespace

bool KnownCode(const QString& code) { return LangIndex(code) >= 0; }

QString Lookup(const QString& code, const char* context,
               const char* source_text) {
  const int kLang = LangIndex(code);
  if (kLang < 0) {
    return {};
  }
  // Linear scan over ~135 rows, only on widget build and language
  // switch; a QHash is the upgrade if this ever outgrows it.
  const auto kLookupIn = [&](const auto& table) -> QString {
    for (const Entry& entry : table) {
      if (std::strcmp(entry.context, context) == 0 &&
          std::strcmp(entry.source, source_text) == 0) {
        return QString::fromUtf8(entry.tr[static_cast<std::size_t>(kLang)]);
      }
    }
    return {};
  };
  const QString kHit = kLookupIn(kTable);
  return kHit.isEmpty() ? kLookupIn(kTableExtra) : kHit;
}

}  // namespace tauriel::i18n