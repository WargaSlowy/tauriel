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