#include "context/quest_explanation_grounding.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

#include "core/logging.h"
#include "core/utility.h"
#include "translation/arabic_grammar_guard.h"
#include "translation/arabic_name_renderer.h"
#include "translation/arabic_quality_gate.h"

namespace
{

enum class SemanticKind
{
    Action,
    LocationCue,
    Object,
    Descriptor,
    Context
};

struct SemanticLexiconEntry
{
    QString canonical;
    SemanticKind kind = SemanticKind::Context;
    QStringList englishForms;
    QStringList arabicForms;
};

struct SemanticFeatures
{
    QString normalizedText;
    QStringList allTokens;
    QStringList contentTokens;
    QStringList unknownContentTokens;
    QStringList locationPayloadTokens;
    QSet<QString> concepts;
    QSet<QString> actions;
    QSet<QString> locationCues;
    QHash<QString, QStringList> conceptTokens;
};

const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
const QRegularExpression kSentenceSplitPattern(QStringLiteral("[.!?؟]+"));
const QRegularExpression kArabicDiacritics(
    QStringLiteral("[\\x{0610}-\\x{061A}\\x{064B}-\\x{065F}\\x{0670}\\x{06D6}-\\x{06ED}]"));
const QRegularExpression kTokenPattern(QStringLiteral("[\\p{L}\\p{N}]+"));
const QStringList kSpeculationTerms{
    QStringLiteral("ربما"),
    QStringLiteral("على الأرجح"),
    QStringLiteral("قد يكون"),
    QStringLiteral("يبدو أن"),
    QStringLiteral("من المحتمل")
};
const QStringList kSequencingTerms{
    QStringLiteral("ثم"),
    QStringLiteral("بعد ذلك"),
    QStringLiteral("بعدها"),
    QStringLiteral("لاحقًا"),
    QStringLiteral("لاحقا"),
    QStringLiteral("من ثم")
};
const QStringList kQuestHelpBannedPhrases{
    QStringLiteral("كما يظهر في سجل المهام"),
    QStringLiteral("هذه المهمة تدور حول"),
    QStringLiteral("المطلوب منك الآن هو تنفيذ الهدف الظاهر حاليًا"),
    QStringLiteral("المطلوب منك الآن هو تنفيذ الهدف الظاهر حاليا"),
    QStringLiteral("لا تظهر في البيانات المقروءة خطوة أدق"),
    QStringLiteral("لا تظهر في البيانات المقروءة خطوة أدق من تنفيذ الهدف الحالي"),
    QStringLiteral("المهمة تتطلب الوصول إلى المكان المحدد لمتابعة التقدم"),
    QStringLiteral("المهمة تركز على تنفيذ الهدف الحالي للوصول إلى الخطوة التالية"),
    QStringLiteral("تابع الهدف الحالي"),
    QStringLiteral("نفذ الهدف الحالي"),
    QStringLiteral("المكان المحدد"),
    QStringLiteral("الهدف المطلوب"),
    QStringLiteral("العناصر المطلوبة"),
    QStringLiteral("الشخصية المطلوبة")
};
const QSet<QString> kIncompleteTitleTailTokens{
    QStringLiteral("and"),
    QStringLiteral("or"),
    QStringLiteral("of"),
    QStringLiteral("the"),
    QStringLiteral("to"),
    QStringLiteral("for"),
    QStringLiteral("with"),
    QStringLiteral("in"),
    QStringLiteral("at"),
    QStringLiteral("from"),
    QStringLiteral("into"),
    QStringLiteral("onto"),
    QStringLiteral("upon"),
    QStringLiteral("within"),
    QStringLiteral("inside"),
    QStringLiteral("outside"),
    QStringLiteral("و"),
    QStringLiteral("في"),
    QStringLiteral("من"),
    QStringLiteral("إلى"),
    QStringLiteral("الى")
};
const QSet<QString> kEnglishStopwords{
    QStringLiteral("a"),
    QStringLiteral("an"),
    QStringLiteral("and"),
    QStringLiteral("at"),
    QStringLiteral("by"),
    QStringLiteral("for"),
    QStringLiteral("from"),
    QStringLiteral("in"),
    QStringLiteral("into"),
    QStringLiteral("is"),
    QStringLiteral("near"),
    QStringLiteral("of"),
    QStringLiteral("on"),
    QStringLiteral("the"),
    QStringLiteral("this"),
    QStringLiteral("to"),
    QStringLiteral("toward"),
    QStringLiteral("towards"),
    QStringLiteral("under"),
    QStringLiteral("up"),
    QStringLiteral("with")
};
const QSet<QString> kArabicStopwords{
    QStringLiteral("التي"),
    QStringLiteral("الذي"),
    QStringLiteral("الى"),
    QStringLiteral("الي"),
    QStringLiteral("ان"),
    QStringLiteral("او"),
    QStringLiteral("أو"),
    QStringLiteral("بان"),
    QStringLiteral("بين"),
    QStringLiteral("ثم"),
    QStringLiteral("ذلك"),
    QStringLiteral("عن"),
    QStringLiteral("على"),
    QStringLiteral("في"),
    QStringLiteral("كان"),
    QStringLiteral("كما"),
    QStringLiteral("ل"),
    QStringLiteral("له"),
    QStringLiteral("ما"),
    QStringLiteral("مع"),
    QStringLiteral("من"),
    QStringLiteral("هذه"),
    QStringLiteral("هذا"),
    QStringLiteral("هو"),
    QStringLiteral("هي")
};

const QList<SemanticLexiconEntry> &semanticLexicon()
{
    static const QList<SemanticLexiconEntry> entries{
        {QStringLiteral("act_find"), SemanticKind::Action, {QStringLiteral("find"), QStringLiteral("look"), QStringLiteral("search"), QStringLiteral("seek"), QStringLiteral("locate")}, {QStringLiteral("ابحث"), QStringLiteral("اعثر"), QStringLiteral("جد"), QStringLiteral("فتش")}},
        {QStringLiteral("act_go"), SemanticKind::Action, {QStringLiteral("go"), QStringLiteral("head"), QStringLiteral("reach"), QStringLiteral("travel"), QStringLiteral("proceed"), QStringLiteral("visit")}, {QStringLiteral("اذهب"), QStringLiteral("توجه"), QStringLiteral("اتجه"), QStringLiteral("اصل"), QStringLiteral("زر")}},
        {QStringLiteral("act_return"), SemanticKind::Action, {QStringLiteral("return"), QStringLiteral("report")}, {QStringLiteral("ارجع"), QStringLiteral("عد")}},
        {QStringLiteral("act_talk"), SemanticKind::Action, {QStringLiteral("talk"), QStringLiteral("speak"), QStringLiteral("ask")}, {QStringLiteral("تحدث"), QStringLiteral("تكلم"), QStringLiteral("اسال"), QStringLiteral("اسأل"), QStringLiteral("سال"), QStringLiteral("سأل")}},
        {QStringLiteral("act_meet"), SemanticKind::Action, {QStringLiteral("meet")}, {QStringLiteral("قابل"), QStringLiteral("التق"), QStringLiteral("التقي")}},
        {QStringLiteral("act_follow"), SemanticKind::Action, {QStringLiteral("follow"), QStringLiteral("track")}, {QStringLiteral("اتبع"), QStringLiteral("تتبع"), QStringLiteral("لاحق")}},
        {QStringLiteral("act_collect"), SemanticKind::Action, {QStringLiteral("collect"), QStringLiteral("gather"), QStringLiteral("pick"), QStringLiteral("take")}, {QStringLiteral("اجمع"), QStringLiteral("التقط"), QStringLiteral("خذ")}},
        {QStringLiteral("act_obtain"), SemanticKind::Action, {QStringLiteral("obtain"), QStringLiteral("acquire"), QStringLiteral("get")}, {QStringLiteral("احصل"), QStringLiteral("اقتني")}},
        {QStringLiteral("act_bring"), SemanticKind::Action, {QStringLiteral("bring"), QStringLiteral("carry")}, {QStringLiteral("احضر"), QStringLiteral("هات"), QStringLiteral("احمل")}},
        {QStringLiteral("act_deliver"), SemanticKind::Action, {QStringLiteral("deliver"), QStringLiteral("give")}, {QStringLiteral("سلم"), QStringLiteral("اعط"), QStringLiteral("أعط")}},
        {QStringLiteral("act_open"), SemanticKind::Action, {QStringLiteral("open")}, {QStringLiteral("افتح")}},
        {QStringLiteral("act_use"), SemanticKind::Action, {QStringLiteral("use"), QStringLiteral("interact")}, {QStringLiteral("استخدم"), QStringLiteral("تفاعل")}},
        {QStringLiteral("act_activate"), SemanticKind::Action, {QStringLiteral("activate")}, {QStringLiteral("فعل"), QStringLiteral("فعّل"), QStringLiteral("نشط"), QStringLiteral("نشّط")}},
        {QStringLiteral("act_enter"), SemanticKind::Action, {QStringLiteral("enter")}, {QStringLiteral("ادخل")}},
        {QStringLiteral("act_investigate"), SemanticKind::Action, {QStringLiteral("investigate"), QStringLiteral("inspect"), QStringLiteral("examine"), QStringLiteral("check")}, {QStringLiteral("حقق"), QStringLiteral("تحقق"), QStringLiteral("تفقد"), QStringLiteral("افحص")}},
        {QStringLiteral("act_explore"), SemanticKind::Action, {QStringLiteral("explore")}, {QStringLiteral("استكشف")}},
        {QStringLiteral("act_defeat"), SemanticKind::Action, {QStringLiteral("defeat"), QStringLiteral("kill"), QStringLiteral("slay"), QStringLiteral("eliminate")}, {QStringLiteral("اهزم"), QStringLiteral("اقتل"), QStringLiteral("تخلص"), QStringLiteral("اقض")}},
        {QStringLiteral("act_destroy"), SemanticKind::Action, {QStringLiteral("destroy"), QStringLiteral("break")}, {QStringLiteral("دمر"), QStringLiteral("حطم"), QStringLiteral("اكسر")}},
        {QStringLiteral("act_unlock"), SemanticKind::Action, {QStringLiteral("unlock")}, {QStringLiteral("افتح"), QStringLiteral("فك"), QStringLiteral("حرر")}},
        {QStringLiteral("act_rescue"), SemanticKind::Action, {QStringLiteral("rescue"), QStringLiteral("save")}, {QStringLiteral("انقذ"), QStringLiteral("أنقذ")}},
        {QStringLiteral("act_assist"), SemanticKind::Action, {QStringLiteral("assist"), QStringLiteral("help")}, {QStringLiteral("ساعد"), QStringLiteral("اعن"), QStringLiteral("أعن")}},
        {QStringLiteral("loc_in"), SemanticKind::LocationCue, {QStringLiteral("in"), QStringLiteral("within"), QStringLiteral("inside")}, {QStringLiteral("في"), QStringLiteral("داخل"), QStringLiteral("ضمن")}},
        {QStringLiteral("loc_to"), SemanticKind::LocationCue, {QStringLiteral("to"), QStringLiteral("toward"), QStringLiteral("towards"), QStringLiteral("into")}, {QStringLiteral("الى"), QStringLiteral("إلى"), QStringLiteral("الي"), QStringLiteral("نحو"), QStringLiteral("باتجاه")}},
        {QStringLiteral("loc_near"), SemanticKind::LocationCue, {QStringLiteral("near"), QStringLiteral("by")}, {QStringLiteral("قرب"), QStringLiteral("بجانب"), QStringLiteral("عند")}},
        {QStringLiteral("loc_under"), SemanticKind::LocationCue, {QStringLiteral("under"), QStringLiteral("beneath")}, {QStringLiteral("تحت")}},
        {QStringLiteral("loc_above"), SemanticKind::LocationCue, {QStringLiteral("above"), QStringLiteral("over")}, {QStringLiteral("فوق")}},
        {QStringLiteral("loc_behind"), SemanticKind::LocationCue, {QStringLiteral("behind")}, {QStringLiteral("خلف"), QStringLiteral("وراء")}},
        {QStringLiteral("obj_key"), SemanticKind::Object, {QStringLiteral("key")}, {QStringLiteral("مفتاح"), QStringLiteral("المفتاح")}},
        {QStringLiteral("obj_tree"), SemanticKind::Object, {QStringLiteral("tree")}, {QStringLiteral("شجرة"), QStringLiteral("شجره"), QStringLiteral("الشجرة"), QStringLiteral("الشجره")}},
        {QStringLiteral("obj_guard"), SemanticKind::Object, {QStringLiteral("guard")}, {QStringLiteral("حارس"), QStringLiteral("الحارس")}},
        {QStringLiteral("obj_door"), SemanticKind::Object, {QStringLiteral("door")}, {QStringLiteral("باب"), QStringLiteral("الباب")}},
        {QStringLiteral("obj_gate"), SemanticKind::Object, {QStringLiteral("gate")}, {QStringLiteral("بوابة"), QStringLiteral("بوابه"), QStringLiteral("البوابة"), QStringLiteral("البوابه")}},
        {QStringLiteral("obj_chest"), SemanticKind::Object, {QStringLiteral("chest")}, {QStringLiteral("صندوق"), QStringLiteral("الصندوق")}},
        {QStringLiteral("obj_book"), SemanticKind::Object, {QStringLiteral("book")}, {QStringLiteral("كتاب"), QStringLiteral("الكتاب")}},
        {QStringLiteral("obj_note"), SemanticKind::Object, {QStringLiteral("note")}, {QStringLiteral("ملاحظة"), QStringLiteral("ملاحظه"), QStringLiteral("الملاحظة"), QStringLiteral("الملاحظه")}},
        {QStringLiteral("obj_letter"), SemanticKind::Object, {QStringLiteral("letter")}, {QStringLiteral("رسالة"), QStringLiteral("رساله"), QStringLiteral("الرسالة"), QStringLiteral("الرساله")}},
        {QStringLiteral("obj_switch"), SemanticKind::Object, {QStringLiteral("switch")}, {QStringLiteral("مبدل"), QStringLiteral("مبدّل"), QStringLiteral("المبدل"), QStringLiteral("المبدّل")}},
        {QStringLiteral("obj_seal"), SemanticKind::Object, {QStringLiteral("seal")}, {QStringLiteral("ختم"), QStringLiteral("الختم")}},
        {QStringLiteral("obj_statue"), SemanticKind::Object, {QStringLiteral("statue")}, {QStringLiteral("تمثال"), QStringLiteral("التمثال")}},
        {QStringLiteral("obj_fragment"), SemanticKind::Object, {QStringLiteral("fragment")}, {QStringLiteral("شظية"), QStringLiteral("شظيه"), QStringLiteral("الشظية"), QStringLiteral("الشظيه")}},
        {QStringLiteral("obj_relic"), SemanticKind::Object, {QStringLiteral("relic")}, {QStringLiteral("أثر"), QStringLiteral("اثر"), QStringLiteral("الأثر"), QStringLiteral("الاثر"), QStringLiteral("قطعة"), QStringLiteral("قطعه")}},
        {QStringLiteral("obj_device"), SemanticKind::Object, {QStringLiteral("device")}, {QStringLiteral("جهاز"), QStringLiteral("الجهاز")}},
        {QStringLiteral("obj_mechanism"), SemanticKind::Object, {QStringLiteral("mechanism")}, {QStringLiteral("آلية"), QStringLiteral("اليه"), QStringLiteral("الآلية"), QStringLiteral("الاليه"), QStringLiteral("آليه")}},
        {QStringLiteral("obj_person"), SemanticKind::Object, {QStringLiteral("person"), QStringLiteral("someone")}, {QStringLiteral("شخص"), QStringLiteral("الشخص")}},
        {QStringLiteral("obj_enemy"), SemanticKind::Object, {QStringLiteral("enemy")}, {QStringLiteral("عدو"), QStringLiteral("العدو")}},
        {QStringLiteral("ctx_castle"), SemanticKind::Context, {QStringLiteral("castle")}, {QStringLiteral("قلعة"), QStringLiteral("قلعه"), QStringLiteral("القلعة"), QStringLiteral("القلعه")}},
        {QStringLiteral("ctx_cave"), SemanticKind::Context, {QStringLiteral("cave")}, {QStringLiteral("كهف"), QStringLiteral("الكهف")}},
        {QStringLiteral("ctx_village"), SemanticKind::Context, {QStringLiteral("village")}, {QStringLiteral("قرية"), QStringLiteral("قريه"), QStringLiteral("القرية"), QStringLiteral("القريه")}},
        {QStringLiteral("ctx_forest"), SemanticKind::Context, {QStringLiteral("forest"), QStringLiteral("woods")}, {QStringLiteral("غابة"), QStringLiteral("غابه"), QStringLiteral("الغابة"), QStringLiteral("الغابه")}},
        {QStringLiteral("ctx_oasis"), SemanticKind::Context, {QStringLiteral("oasis")}, {QStringLiteral("واحة"), QStringLiteral("واحه"), QStringLiteral("الواحة"), QStringLiteral("الواحه")}},
        {QStringLiteral("ctx_shrine"), SemanticKind::Context, {QStringLiteral("shrine")}, {QStringLiteral("مزار"), QStringLiteral("المزار"), QStringLiteral("ضريح"), QStringLiteral("الضريح")}},
        {QStringLiteral("ctx_temple"), SemanticKind::Context, {QStringLiteral("temple")}, {QStringLiteral("معبد"), QStringLiteral("المعبد")}},
        {QStringLiteral("ctx_camp"), SemanticKind::Context, {QStringLiteral("camp")}, {QStringLiteral("معسكر"), QStringLiteral("المعسكر"), QStringLiteral("مخيم"), QStringLiteral("المخيم")}},
        {QStringLiteral("ctx_ruins"), SemanticKind::Context, {QStringLiteral("ruins"), QStringLiteral("ruin")}, {QStringLiteral("خرائب"), QStringLiteral("الخرائب"), QStringLiteral("أطلال"), QStringLiteral("اطلال")}},
        {QStringLiteral("ctx_house"), SemanticKind::Context, {QStringLiteral("house"), QStringLiteral("home")}, {QStringLiteral("منزل"), QStringLiteral("المنزل"), QStringLiteral("بيت"), QStringLiteral("البيت")}},
        {QStringLiteral("ctx_room"), SemanticKind::Context, {QStringLiteral("room")}, {QStringLiteral("غرفة"), QStringLiteral("غرفه"), QStringLiteral("الغرفة"), QStringLiteral("الغرفه")}},
        {QStringLiteral("ctx_tower"), SemanticKind::Context, {QStringLiteral("tower")}, {QStringLiteral("برج"), QStringLiteral("البرج")}},
        {QStringLiteral("ctx_bridge"), SemanticKind::Context, {QStringLiteral("bridge")}, {QStringLiteral("جسر"), QStringLiteral("الجسر")}},
        {QStringLiteral("ctx_river"), SemanticKind::Context, {QStringLiteral("river")}, {QStringLiteral("نهر"), QStringLiteral("النهر")}},
        {QStringLiteral("ctx_beach"), SemanticKind::Context, {QStringLiteral("beach"), QStringLiteral("shore")}, {QStringLiteral("شاطئ"), QStringLiteral("الشاطئ"), QStringLiteral("ساحل"), QStringLiteral("الساحل")}},
        {QStringLiteral("ctx_valley"), SemanticKind::Context, {QStringLiteral("valley")}, {QStringLiteral("وادي"), QStringLiteral("الوادي")}},
        {QStringLiteral("ctx_mountain"), SemanticKind::Context, {QStringLiteral("mountain")}, {QStringLiteral("جبل"), QStringLiteral("الجبل")}},
        {QStringLiteral("mod_magic"), SemanticKind::Descriptor, {QStringLiteral("magic"), QStringLiteral("magical")}, {QStringLiteral("سحري"), QStringLiteral("السحري"), QStringLiteral("سحرية"), QStringLiteral("السحرية")}},
        {QStringLiteral("mod_abandoned"), SemanticKind::Descriptor, {QStringLiteral("abandoned"), QStringLiteral("deserted")}, {QStringLiteral("مهجور"), QStringLiteral("المهجور"), QStringLiteral("مهجورة"), QStringLiteral("المهجورة")}},
        {QStringLiteral("mod_sacred"), SemanticKind::Descriptor, {QStringLiteral("sacred"), QStringLiteral("holy")}, {QStringLiteral("مقدس"), QStringLiteral("المقدس"), QStringLiteral("مقدسة"), QStringLiteral("المقدسة")}},
        {QStringLiteral("mod_ancient"), SemanticKind::Descriptor, {QStringLiteral("ancient"), QStringLiteral("old")}, {QStringLiteral("قديم"), QStringLiteral("القديم"), QStringLiteral("قديمة"), QStringLiteral("القديمة"), QStringLiteral("عتيق"), QStringLiteral("عتيقة")}},
        {QStringLiteral("mod_hidden"), SemanticKind::Descriptor, {QStringLiteral("hidden"), QStringLiteral("secret")}, {QStringLiteral("مخفي"), QStringLiteral("المخفي"), QStringLiteral("سري"), QStringLiteral("السري"), QStringLiteral("سرية"), QStringLiteral("السرية")}},
        {QStringLiteral("mod_mysterious"), SemanticKind::Descriptor, {QStringLiteral("mysterious")}, {QStringLiteral("غامض"), QStringLiteral("الغامض"), QStringLiteral("غامضة"), QStringLiteral("الغامضة")}},
        {QStringLiteral("mod_broken"), SemanticKind::Descriptor, {QStringLiteral("broken"), QStringLiteral("damaged")}, {QStringLiteral("مكسور"), QStringLiteral("المكسور"), QStringLiteral("محطم"), QStringLiteral("المحطم"), QStringLiteral("متضرر")}},
        {QStringLiteral("mod_locked"), SemanticKind::Descriptor, {QStringLiteral("locked"), QStringLiteral("sealed")}, {QStringLiteral("مغلق"), QStringLiteral("المغلق"), QStringLiteral("مختوم"), QStringLiteral("المختوم")}}
    };
    return entries;
}

QString normalizeArabicComparable(QString text)
{
    text = text.normalized(QString::NormalizationForm_KC);
    text = text.toCaseFolded();
    text.remove(kArabicDiacritics);
    text.remove(QChar(0x0640));
    text.replace(QChar(0x0623), QChar(0x0627));
    text.replace(QChar(0x0625), QChar(0x0627));
    text.replace(QChar(0x0622), QChar(0x0627));
    text.replace(QChar(0x0671), QChar(0x0627));
    text.replace(QChar(0x0649), QChar(0x064A));
    text.replace(QChar(0x0624), QChar(0x0648));
    text.replace(QChar(0x0626), QChar(0x064A));
    text.replace(QChar(0x0629), QChar(0x0647));
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}\\s]")), QStringLiteral(" "));
    return text.simplified();
}

QString normalizeSourceComparable(QString text)
{
    return Utility::normalizeComparableText(text);
}

QStringList tokenized(const QString &text)
{
    QStringList tokens;
    QRegularExpressionMatchIterator iterator = kTokenPattern.globalMatch(text);
    while (iterator.hasNext())
    {
        const QString token = iterator.next().captured(0).trimmed();
        if (!token.isEmpty())
        {
            tokens.append(token);
        }
    }
    return tokens;
}

QStringList uniqueList(const QStringList &tokens)
{
    QStringList unique;
    QSet<QString> seen;
    for (const QString &token : tokens)
    {
        if (!seen.contains(token))
        {
            seen.insert(token);
            unique.append(token);
        }
    }
    return unique;
}

bool containsAny(const QString &text, const QStringList &terms)
{
    for (const QString &term : terms)
    {
        if (text.contains(term, Qt::CaseInsensitive))
        {
            return true;
        }
    }
    return false;
}

bool looksArabic(const QString &text)
{
    return kArabicLetterPattern.match(text).hasMatch();
}

bool isStopword(const QString &token, const bool arabic)
{
    const QString normalized = arabic ? normalizeArabicComparable(token) : normalizeSourceComparable(token);
    return arabic ? kArabicStopwords.contains(normalized) : kEnglishStopwords.contains(normalized);
}

QString conceptForToken(const QString &token, const bool arabic, SemanticKind *kind)
{
    const QString normalizedToken = arabic ? normalizeArabicComparable(token) : normalizeSourceComparable(token);
    for (const SemanticLexiconEntry &entry : semanticLexicon())
    {
        const QStringList forms = arabic ? entry.arabicForms : entry.englishForms;
        for (const QString &form : forms)
        {
            const QString normalizedForm = arabic ? normalizeArabicComparable(form) : normalizeSourceComparable(form);
            if (normalizedToken == normalizedForm)
            {
                if (kind != nullptr)
                {
                    *kind = entry.kind;
                }
                return entry.canonical;
            }
        }
    }
    return {};
}

bool isLocationCueToken(const QString &token, const bool arabic, QString *canonicalCue)
{
    SemanticKind kind = SemanticKind::Context;
    const QString canonical = conceptForToken(token, arabic, &kind);
    if (kind == SemanticKind::LocationCue && !canonical.isEmpty())
    {
        if (canonicalCue != nullptr)
        {
            *canonicalCue = canonical;
        }
        return true;
    }
    return false;
}

SemanticFeatures extractSemanticFeatures(const QString &text, const bool arabic)
{
    SemanticFeatures features;
    features.normalizedText = arabic ? normalizeArabicComparable(text) : normalizeSourceComparable(text);
    features.allTokens = tokenized(features.normalizedText);

    for (int index = 0; index < features.allTokens.size(); ++index)
    {
        const QString token = features.allTokens.at(index);

        QString locationCue;
        if (isLocationCueToken(token, arabic, &locationCue))
        {
            features.concepts.insert(locationCue);
            features.locationCues.insert(locationCue);
            features.conceptTokens[locationCue].append(token);
            for (int payloadIndex = index + 1; payloadIndex < qMin(index + 4, features.allTokens.size()); ++payloadIndex)
            {
                const QString payloadToken = features.allTokens.at(payloadIndex);
                QString nestedLocationCue;
                if (isLocationCueToken(payloadToken, arabic, &nestedLocationCue))
                {
                    break;
                }
                if (!isStopword(payloadToken, arabic))
                {
                    features.locationPayloadTokens.append(payloadToken);
                }
            }
            continue;
        }

        if (isStopword(token, arabic))
        {
            continue;
        }

        features.contentTokens.append(token);

        SemanticKind kind = SemanticKind::Context;
        const QString canonical = conceptForToken(token, arabic, &kind);
        if (canonical.isEmpty())
        {
            features.unknownContentTokens.append(token);
            continue;
        }

        features.concepts.insert(canonical);
        features.conceptTokens[canonical].append(token);
        if (kind == SemanticKind::Action)
        {
            features.actions.insert(canonical);
        }
    }

    features.contentTokens = uniqueList(features.contentTokens);
    features.unknownContentTokens = uniqueList(features.unknownContentTokens);
    features.locationPayloadTokens = uniqueList(features.locationPayloadTokens);
    for (auto it = features.conceptTokens.begin(); it != features.conceptTokens.end(); ++it)
    {
        it.value() = uniqueList(it.value());
    }
    return features;
}

QStringList sortedTokens(const QStringList &tokens)
{
    QStringList sorted = uniqueList(tokens);
    std::sort(sorted.begin(), sorted.end());
    return sorted;
}

QStringList unsupportedSemanticTokens(const SemanticFeatures &source,
                                      const SemanticFeatures &translated)
{
    QStringList unsupported;

    for (const QString &action : translated.actions)
    {
        if (!source.actions.contains(action))
        {
            unsupported.append(translated.conceptTokens.value(action));
        }
    }

    for (const QString &semanticConcept : translated.concepts)
    {
        if (!source.concepts.contains(semanticConcept))
        {
            unsupported.append(translated.conceptTokens.value(semanticConcept));
        }
    }

    if (!translated.locationCues.isEmpty() && source.locationCues.isEmpty())
    {
        unsupported.append(translated.locationPayloadTokens);
    }

    int remainingUnknownBudget = source.unknownContentTokens.size();
    for (const QString &token : translated.unknownContentTokens)
    {
        if (remainingUnknownBudget > 0)
        {
            --remainingUnknownBudget;
            continue;
        }
        unsupported.append(token);
    }

    return uniqueList(unsupported);
}

bool isSemanticallyGrounded(const QString &ocrText,
                            const QString &explanationText,
                            QStringList *ocrTokens,
                            QStringList *explanationTokens,
                            QStringList *unsupportedTokens)
{
    const SemanticFeatures source = extractSemanticFeatures(ocrText, false);
    const SemanticFeatures translated = extractSemanticFeatures(explanationText, true);
    const QStringList unsupported = unsupportedSemanticTokens(source, translated);

    if (ocrTokens != nullptr)
    {
        QStringList tokens = source.contentTokens;
        tokens.append(source.locationPayloadTokens);
        *ocrTokens = sortedTokens(tokens);
    }
    if (explanationTokens != nullptr)
    {
        QStringList tokens = translated.contentTokens;
        tokens.append(translated.locationPayloadTokens);
        *explanationTokens = sortedTokens(tokens);
    }
    if (unsupportedTokens != nullptr)
    {
        *unsupportedTokens = sortedTokens(unsupported);
    }

    return unsupported.isEmpty();
}

bool isSemanticallyGrounded(const QString &ocrText, const QString &explanationText)
{
    return isSemanticallyGrounded(ocrText, explanationText, nullptr, nullptr, nullptr);
}

bool validateField(const QString &source,
                   const QString &translated,
                   const QuestFieldRole role,
                   QString *reason)
{
    const QString normalizedSource = Utility::normalizeDisplayText(source);
    const QString normalizedTranslated = Utility::normalizeDisplayText(translated);
    if (normalizedSource.isEmpty())
    {
        if (normalizedTranslated.isEmpty())
        {
            return true;
        }
        if (reason != nullptr)
        {
            *reason = QStringLiteral("unexpected_translated_field");
        }
        return false;
    }
    if (normalizedTranslated.isEmpty()
        || !looksArabic(normalizedTranslated))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("missing_arabic_translation");
        }
        return false;
    }
    const bool allowsNarrativeHedging = role == QuestFieldRole::Description;
    if (normalizedTranslated.contains(QStringLiteral("http://"))
        || normalizedTranslated.contains(QStringLiteral("https://"))
        || normalizedTranslated.contains(QStringLiteral("```"))
        || (!allowsNarrativeHedging && containsAny(normalizedTranslated, kSpeculationTerms)))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("unsupported_translation_content");
        }
        return false;
    }
    if ((role == QuestFieldRole::Title || role == QuestFieldRole::Objective)
        && containsAny(normalizedTranslated, kSequencingTerms))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("unsupported_extra_step");
        }
        return false;
    }

    const int translatedWords = normalizedTranslated.count(QLatin1Char(' ')) + 1;
    const int translatedLength = normalizedTranslated.size();
    const int maxLength = qMax(40, normalizedSource.size() * (role == QuestFieldRole::Title ? 4 : (role == QuestFieldRole::Description ? 9 : 6)) + 20);
    const int maxWords = role == QuestFieldRole::Title ? 10 : (role == QuestFieldRole::Objective ? 22 : (role == QuestFieldRole::Location ? 18 : 140));
    const int sentenceCount = normalizedTranslated.split(kSentenceSplitPattern, Qt::SkipEmptyParts).size();
    if (translatedLength > maxLength
        || translatedWords > maxWords
        || (role != QuestFieldRole::Description && sentenceCount > 2)
        || (role == QuestFieldRole::Description && sentenceCount > 5))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("translation_exceeds_source_shape");
        }
        return false;
    }

    return true;
}

bool validateOptionalFieldOrClear(const QString &source,
                                  QString *translated,
                                  const QuestFieldRole role,
                                  QStringList *degradedSections,
                                  const QString &sectionName)
{
    if (translated == nullptr)
    {
        return true;
    }

    QString reason;
    if (validateField(source, *translated, role, &reason))
    {
        return true;
    }

    translated->clear();
    if (degradedSections != nullptr && !sectionName.trimmed().isEmpty())
    {
        degradedSections->append(sectionName.trimmed());
    }
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("grounding_optional_section_dropped section='%1' reason='%2'")
                .arg(sectionName, reason));
    return true;
}

bool validateExplanationSection(const QString &source,
                                const QString &translated,
                                const bool required,
                                const int maxWords,
                                QString *reason)
{
    const QString normalizedSource = Utility::normalizeDisplayText(source);
    const QString normalizedTranslated = Utility::normalizeDisplayText(translated);
    if (normalizedTranslated.isEmpty())
    {
        if (required)
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("missing_explanation_section");
            }
            return false;
        }
        return true;
    }
    if (!looksArabic(normalizedTranslated))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("missing_arabic_explanation");
        }
        return false;
    }
    if (containsAny(normalizedTranslated, kSpeculationTerms)
        || normalizedTranslated.contains(QStringLiteral("http://"))
        || normalizedTranslated.contains(QStringLiteral("https://")))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("unsupported_explanation_content");
        }
        return false;
    }
    if (normalizedTranslated.count(QLatin1Char(' ')) + 1 > maxWords)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("explanation_section_too_long");
        }
        return false;
    }
    if (!normalizedSource.isEmpty() && !isSemanticallyGrounded(normalizedSource, normalizedTranslated))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("semantic_grounding_failed");
        }
        return false;
    }
    return true;
}

QString normalizedComparable(const QString &text)
{
    return Utility::normalizeComparableText(text);
}

QString ensureTerminalPunctuation(QString text)
{
    text = Utility::normalizeDisplayText(text);
    if (text.isEmpty())
    {
        return {};
    }

    const QChar last = text.back();
    if (last == QLatin1Char('.')
        || last == QLatin1Char('!')
        || last == QLatin1Char('?')
        || last == QChar(0x061F)
        || last == QChar(0x06D4))
    {
        return text;
    }

    return text + QChar(0x06D4);
}

QString trimmedSentence(QString text, const int maxWords)
{
    text = Utility::normalizeDisplayText(text);
    if (text.isEmpty())
    {
        return {};
    }

    const QStringList words = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.size() <= maxWords)
    {
        return ensureTerminalPunctuation(text);
    }

    return ensureTerminalPunctuation(words.mid(0, maxWords).join(QLatin1Char(' ')));
}

bool containsBannedQuestHelpPhrase(const QString &text)
{
    return containsAny(Utility::normalizeDisplayText(text), kQuestHelpBannedPhrases);
}

bool containsLowInformationQuestTemplate(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const QString comparable = normalizedComparable(normalized);
    const QStringList genericFragments{
        QStringLiteral("المكان المحدد"),
        QStringLiteral("الهدف الحالي"),
        QStringLiteral("الهدف المطلوب"),
        QStringLiteral("العناصر المطلوبة"),
        QStringLiteral("الشخصية المطلوبة"),
        QStringLiteral("الجهة المطلوبة"),
        QStringLiteral("لمتابعة التقدم"),
        QStringLiteral("التقدم الحالي"),
        QStringLiteral("تنفيذ هذه الخطوة"),
        QStringLiteral("الوصول إلى الخطوة التالية"),
        QStringLiteral("للوصول إلى الخطوة التالية"),
        QStringLiteral("إكمال التقدم الحالي"),
        QStringLiteral("لفتح التقدم التالي")
    };
    for (const QString &fragment : genericFragments)
    {
        if (comparable.contains(normalizedComparable(fragment)))
        {
            return true;
        }
    }

    return false;
}

int comparableOccurrenceCount(const QString &text, const QString &needle)
{
    const QString normalizedText = normalizedComparable(text);
    const QString normalizedNeedle = normalizedComparable(needle);
    if (normalizedText.isEmpty() || normalizedNeedle.isEmpty())
    {
        return 0;
    }

    int count = 0;
    int index = 0;
    while ((index = normalizedText.indexOf(normalizedNeedle, index)) >= 0)
    {
        ++count;
        index += normalizedNeedle.size();
    }
    return count;
}

bool repeatsQuestTitleExcessively(const QString &title, const QString &text)
{
    const QString normalizedTitle = Utility::normalizeDisplayText(title);
    if (normalizedTitle.isEmpty())
    {
        return false;
    }

    return comparableOccurrenceCount(text, normalizedTitle) > 1;
}

QStringList latinTokens(const QString &text)
{
    QStringList tokens;
    static const QRegularExpression pattern(QStringLiteral("[A-Za-z][A-Za-z'_-]{1,}"));
    QRegularExpressionMatchIterator iterator = pattern.globalMatch(text);
    while (iterator.hasNext())
    {
        const QString token = iterator.next().captured(0).trimmed();
        if (!token.isEmpty())
        {
            tokens.append(token);
        }
    }
    return uniqueList(tokens);
}

bool hasSuspiciousLatinBlend(const QString &text, const QString &sourceText)
{
    const QString normalizedSource = normalizedComparable(sourceText);
    int unexpectedLatinTokens = 0;
    for (const QString &token : latinTokens(text))
    {
        const QString normalizedToken = normalizedComparable(token);
        if (normalizedToken.isEmpty()
            || (!normalizedSource.isEmpty() && normalizedSource.contains(normalizedToken)))
        {
            continue;
        }

        ++unexpectedLatinTokens;
        if (unexpectedLatinTokens >= 3)
        {
            return true;
        }
    }

    return false;
}

bool isMeaninglessRestatement(const QString &candidate, const QString &reference)
{
    const QString normalizedCandidate = normalizedComparable(candidate);
    const QString normalizedReference = normalizedComparable(reference);
    if (normalizedCandidate.isEmpty() || normalizedReference.isEmpty())
    {
        return false;
    }

    if (QuestObjectiveExtractor::looksEquivalent(normalizedCandidate, normalizedReference))
    {
        return true;
    }

    const QString displayCandidate = Utility::normalizeDisplayText(candidate);
    static const QStringList kMeaningfulExtensionSignals{
        QStringLiteral("ثم "),
        QStringLiteral("ثم قم"),
        QStringLiteral("بعد ذلك"),
        QStringLiteral("بعدها"),
        QStringLiteral("لاحقًا"),
        QStringLiteral("وأعد"),
        QStringLiteral("ثم أعد"),
        QStringLiteral("ثم عد"),
        QStringLiteral("إلى المعسكر"),
        QStringLiteral("إلى المخيم")
    };
    for (const QString &signal : kMeaningfulExtensionSignals)
    {
        if (displayCandidate.contains(signal))
        {
            return false;
        }
    }

    const int candidateWords = Utility::normalizeDisplayText(candidate).split(QRegularExpression(QStringLiteral("\\s+")),
                                                                              Qt::SkipEmptyParts).size();
    const int referenceWords = Utility::normalizeDisplayText(reference).split(QRegularExpression(QStringLiteral("\\s+")),
                                                                              Qt::SkipEmptyParts).size();
    return normalizedCandidate.contains(normalizedReference)
        && candidateWords <= referenceWords + 4;
}

bool sectionFailsQualityGate(const QString &sectionText,
                             const QString &sourceText,
                             const QString &questTitle,
                             const QString &objectiveText,
                             const bool treatAsBriefContext,
                             QString *reason)
{
    const QString normalizedSection = Utility::normalizeDisplayText(sectionText);
    if (normalizedSection.isEmpty())
    {
        return false;
    }
    if (containsBannedQuestHelpPhrase(normalizedSection))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("contains_banned_filler");
        }
        return true;
    }
    if (repeatsQuestTitleExcessively(questTitle, normalizedSection))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("title_repeated_excessively");
        }
        return true;
    }
    if (hasSuspiciousLatinBlend(normalizedSection, sourceText))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("broken_arabic_english_blend");
        }
        return true;
    }
    if (containsLowInformationQuestTemplate(normalizedSection))
    {
        if (reason != nullptr)
        {
            *reason = treatAsBriefContext
                ? QStringLiteral("generic_brief_context")
                : QStringLiteral("generic_next_step");
        }
        return true;
    }

    ArabicQualityGate qualityGate;
    const ArabicQualityAssessment assessment = qualityGate.assess(sourceText, normalizedSection);
    if (assessment.decision == ArabicQualityDecision::TechnicalInvalid
        && assessment.unprotectedLatinTokenCount >= 2)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("arabic_quality_needs_refinement");
        }
        return true;
    }

    if (isMeaninglessRestatement(normalizedSection, objectiveText))
    {
        if (reason != nullptr)
        {
            *reason = treatAsBriefContext
                ? QStringLiteral("low_information_restatement")
                : QStringLiteral("next_step_restates_objective");
        }
        return true;
    }

    return false;
}

QSet<QString> actionConceptsForText(const QString &text)
{
    const SemanticFeatures features = extractSemanticFeatures(text, looksArabic(text));
    return features.actions;
}

bool actionConceptsContain(const QSet<QString> &actions, const QString &actionKey)
{
    return actions.contains(actionKey);
}

bool titleLooksIncomplete(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }
    if (normalized.endsWith(QLatin1Char('-'))
        || normalized.endsWith(QLatin1Char(':'))
        || normalized.endsWith(QLatin1Char('/'))
        || normalized.endsWith(QLatin1Char('&')))
    {
        return true;
    }

    const QStringList words = normalized.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty())
    {
        return false;
    }

    QString lastWord = words.back();
    lastWord.remove(QRegularExpression(QStringLiteral("^[^\\p{L}\\p{N}]+|[^\\p{L}\\p{N}]+$")));
    if (lastWord.isEmpty())
    {
        return true;
    }

    return kIncompleteTitleTailTokens.contains(lastWord.toCaseFolded());
}

bool titleLooksLikeNoise(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    static const QRegularExpression distancePattern(QStringLiteral("^\\d{2,6}\\s*(?:m|km|ft|yd)$"),
                                                    QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression embeddedDistancePattern(QStringLiteral("^\\d{2,6}[A-Za-z]$"));
    if (distancePattern.match(normalized).hasMatch() || embeddedDistancePattern.match(normalized).hasMatch())
    {
        return true;
    }

    const QString comparable = Utility::normalizeComparableText(normalized);
    return comparable == QStringLiteral("world quests")
        || comparable == QStringLiteral("quest list")
        || comparable == QStringLiteral("quests")
        || comparable == QStringLiteral("event details");
}

QString resolvedQuestTitleForDisplay(const QString &candidate)
{
    const QString normalized = Utility::normalizeDisplayText(candidate);
    return (titleLooksIncomplete(normalized) || titleLooksLikeNoise(normalized)) ? QString() : normalized;
}

ArabicNameRenderer &questArabicNameRenderer()
{
    static ArabicNameRenderer renderer;
    return renderer;
}

QString questNameOverride(QString token)
{
    token = Utility::normalizeDisplayText(token).trimmed();
    if (token.isEmpty())
    {
        return {};
    }

    static const QHash<QString, QString> overrides{
        {QStringLiteral("akademiya"), QStringLiteral("الأكاديمية")},
        {QStringLiteral("sumeru"), QStringLiteral("سوميرو")},
        {QStringLiteral("simulanka"), QStringLiteral("سيمولانكا")},
        {QStringLiteral("durin"), QStringLiteral("دورين")},
        {QStringLiteral("paimon"), QStringLiteral("بايمون")},
        {QStringLiteral("daena"), QStringLiteral("داينا")}
    };
    return overrides.value(token.toCaseFolded());
}

QString renderQuestNameToken(const QString &token)
{
    const QString overrideValue = questNameOverride(token);
    if (!overrideValue.isEmpty())
    {
        return overrideValue;
    }
    return Utility::normalizeDisplayText(questArabicNameRenderer().transliterateName(token));
}

QString cleanedEnglishPhrase(QString text)
{
    text = Utility::normalizeDisplayText(text);
    text.remove(QRegularExpression(QStringLiteral("^[\\s\\-:;,\\.]+|[\\s\\-:;,\\.]+$")));
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return text.trimmed();
}

bool englishLooksLikeNameToken(const QString &token)
{
    if (token.isEmpty())
    {
        return false;
    }
    return token.front().isUpper();
}

QString stripArabicDefiniteArticle(QString text)
{
    text = Utility::normalizeDisplayText(text);
    return text.startsWith(QStringLiteral("ال")) ? text.mid(2).trimmed() : text;
}

struct LocalObjectiveTranslation
{
    bool translated = false;
    QString actionKey;
    QString objectiveArabic;
    QString focusArabic;
    QString nextStepArabic;
};

enum class QuestHelpSectionRole
{
    Title,
    Objective,
    BriefContext,
    NextStep
};

QString englishCountArabic(const QString &token)
{
    static const QHash<QString, QString> counts{
        {QStringLiteral("one"), QStringLiteral("واحد")},
        {QStringLiteral("two"), QStringLiteral("اثنين")},
        {QStringLiteral("three"), QStringLiteral("ثلاثة")},
        {QStringLiteral("four"), QStringLiteral("أربعة")},
        {QStringLiteral("five"), QStringLiteral("خمسة")},
        {QStringLiteral("six"), QStringLiteral("ستة")},
        {QStringLiteral("seven"), QStringLiteral("سبعة")},
        {QStringLiteral("eight"), QStringLiteral("ثمانية")},
        {QStringLiteral("nine"), QStringLiteral("تسعة")},
        {QStringLiteral("ten"), QStringLiteral("عشرة")},
        {QStringLiteral("all"), QStringLiteral("كل")}
    };
    return counts.value(token.toCaseFolded());
}

QString englishCountArabicDefinite(const QString &token)
{
    static const QHash<QString, QString> counts{
        {QStringLiteral("one"), QStringLiteral("الواحد")},
        {QStringLiteral("two"), QStringLiteral("الاثنين")},
        {QStringLiteral("three"), QStringLiteral("الثلاثة")},
        {QStringLiteral("four"), QStringLiteral("الأربعة")},
        {QStringLiteral("five"), QStringLiteral("الخمسة")},
        {QStringLiteral("six"), QStringLiteral("الستة")},
        {QStringLiteral("seven"), QStringLiteral("السبعة")},
        {QStringLiteral("eight"), QStringLiteral("الثمانية")},
        {QStringLiteral("nine"), QStringLiteral("التسعة")},
        {QStringLiteral("ten"), QStringLiteral("العشرة")}
    };
    return counts.value(token.toCaseFolded());
}

QString englishAdjectiveArabic(const QString &token)
{
    static const QHash<QString, QString> adjectives{
        {QStringLiteral("lost"), QStringLiteral("الضائعة")},
        {QStringLiteral("missing"), QStringLiteral("المفقودة")},
        {QStringLiteral("hidden"), QStringLiteral("المخفية")},
        {QStringLiteral("broken"), QStringLiteral("المكسورة")},
        {QStringLiteral("ancient"), QStringLiteral("القديمة")},
        {QStringLiteral("sacred"), QStringLiteral("المقدسة")},
        {QStringLiteral("mysterious"), QStringLiteral("الغامضة")},
        {QStringLiteral("locked"), QStringLiteral("المغلقة")}
    };
    return adjectives.value(token.toCaseFolded());
}

QString englishNounArabic(const QString &token, bool *known = nullptr)
{
    static const QHash<QString, QString> nouns{
        {QStringLiteral("book"), QStringLiteral("الكتاب")},
        {QStringLiteral("books"), QStringLiteral("الكتب")},
        {QStringLiteral("key"), QStringLiteral("المفتاح")},
        {QStringLiteral("keys"), QStringLiteral("المفاتيح")},
        {QStringLiteral("guard"), QStringLiteral("الحارس")},
        {QStringLiteral("guards"), QStringLiteral("الحراس")},
        {QStringLiteral("door"), QStringLiteral("الباب")},
        {QStringLiteral("doors"), QStringLiteral("الأبواب")},
        {QStringLiteral("gate"), QStringLiteral("البوابة")},
        {QStringLiteral("gates"), QStringLiteral("البوابات")},
        {QStringLiteral("chest"), QStringLiteral("الصندوق")},
        {QStringLiteral("chests"), QStringLiteral("الصناديق")},
        {QStringLiteral("booklet"), QStringLiteral("الكتيب")},
        {QStringLiteral("note"), QStringLiteral("الملاحظة")},
        {QStringLiteral("notes"), QStringLiteral("الملاحظات")},
        {QStringLiteral("letter"), QStringLiteral("الرسالة")},
        {QStringLiteral("letters"), QStringLiteral("الرسائل")},
        {QStringLiteral("switch"), QStringLiteral("الذراع")},
        {QStringLiteral("switches"), QStringLiteral("الأذرع")},
        {QStringLiteral("seal"), QStringLiteral("الختم")},
        {QStringLiteral("seals"), QStringLiteral("الأختام")},
        {QStringLiteral("statue"), QStringLiteral("التمثال")},
        {QStringLiteral("statues"), QStringLiteral("التماثيل")},
        {QStringLiteral("fragment"), QStringLiteral("الشظية")},
        {QStringLiteral("fragments"), QStringLiteral("الشظايا")},
        {QStringLiteral("ruin"), QStringLiteral("الخرابة")},
        {QStringLiteral("ruins"), QStringLiteral("الخرائب")},
        {QStringLiteral("camp"), QStringLiteral("المعسكر")},
        {QStringLiteral("camps"), QStringLiteral("المعسكرات")},
        {QStringLiteral("city"), QStringLiteral("المدينة")},
        {QStringLiteral("cities"), QStringLiteral("المدن")},
        {QStringLiteral("village"), QStringLiteral("القرية")},
        {QStringLiteral("villages"), QStringLiteral("القرى")},
        {QStringLiteral("base"), QStringLiteral("القاعدة")},
        {QStringLiteral("bases"), QStringLiteral("القواعد")},
        {QStringLiteral("relic"), QStringLiteral("القطعة الأثرية")},
        {QStringLiteral("relics"), QStringLiteral("القطع الأثرية")},
        {QStringLiteral("device"), QStringLiteral("الجهاز")},
        {QStringLiteral("devices"), QStringLiteral("الأجهزة")},
        {QStringLiteral("mechanism"), QStringLiteral("الآلية")},
        {QStringLiteral("mechanisms"), QStringLiteral("الآليات")},
        {QStringLiteral("person"), QStringLiteral("الشخص")},
        {QStringLiteral("people"), QStringLiteral("الأشخاص")},
        {QStringLiteral("enemy"), QStringLiteral("العدو")},
        {QStringLiteral("enemies"), QStringLiteral("الأعداء")},
        {QStringLiteral("area"), QStringLiteral("المنطقة")},
        {QStringLiteral("areas"), QStringLiteral("المناطق")},
        {QStringLiteral("location"), QStringLiteral("الموقع")}
    };
    const QString resolved = nouns.value(token.toCaseFolded());
    if (known != nullptr)
    {
        *known = !resolved.isEmpty();
    }
    return resolved;
}

QString translateEnglishObjectPhrase(QString phrase)
{
    phrase = cleanedEnglishPhrase(phrase);
    if (phrase.isEmpty())
    {
        return {};
    }

    QStringList tokens = phrase.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    QString countArabic;
    QString adjectiveArabic;
    QString nounArabic;
    QStringList preserved;

    while (!tokens.isEmpty()
           && (tokens.front().compare(QStringLiteral("the"), Qt::CaseInsensitive) == 0
               || tokens.front().compare(QStringLiteral("a"), Qt::CaseInsensitive) == 0
               || tokens.front().compare(QStringLiteral("an"), Qt::CaseInsensitive) == 0))
    {
        tokens.removeFirst();
    }

    for (const QString &token : tokens)
    {
        const QString lowered = token.toCaseFolded();
        if (countArabic.isEmpty() && token.toInt() > 0)
        {
            countArabic = token;
            continue;
        }
        if (countArabic.isEmpty() && !englishCountArabic(lowered).isEmpty())
        {
            countArabic = englishCountArabicDefinite(lowered);
            continue;
        }
        if (adjectiveArabic.isEmpty() && !englishAdjectiveArabic(lowered).isEmpty())
        {
            adjectiveArabic = englishAdjectiveArabic(lowered);
            continue;
        }

        bool knownNoun = false;
        const QString translatedNoun = englishNounArabic(lowered, &knownNoun);
        if (knownNoun)
        {
            nounArabic = translatedNoun;
            continue;
        }

        if (englishLooksLikeNameToken(token))
        {
            const QString renderedName = renderQuestNameToken(token);
            preserved.append(renderedName.isEmpty() ? token : renderedName);
        }
    }

    QStringList parts;
    if (!nounArabic.isEmpty())
    {
        const bool numericCount = countArabic.contains(QRegularExpression(QStringLiteral("^\\d+$")));
        if (numericCount)
        {
            parts.append(countArabic);
            parts.append(stripArabicDefiniteArticle(nounArabic));
        }
        else
        {
            parts.append(nounArabic);
        }
        if (!countArabic.isEmpty() && countArabic != QStringLiteral("كل") && !numericCount)
        {
            parts.append(countArabic);
        }
        if (!adjectiveArabic.isEmpty())
        {
            parts.append(numericCount ? stripArabicDefiniteArticle(adjectiveArabic) : adjectiveArabic);
        }
        if (!preserved.isEmpty())
        {
            parts.append(preserved.join(QLatin1Char(' ')));
        }
        return parts.join(QLatin1Char(' '));
    }

    if (!preserved.isEmpty())
    {
        return preserved.join(QLatin1Char(' '));
    }

    return {};
}

QString renderLatinNamesInArabicText(QString text)
{
    text = Utility::normalizeDisplayText(text);
    if (text.isEmpty())
    {
        return {};
    }
    QString rendered = Utility::normalizeDisplayText(questArabicNameRenderer().renderArabicNames(text));
    if (rendered.isEmpty())
    {
        return {};
    }

    static const QRegularExpression kIsolatedLatinTokenPattern(QStringLiteral("\\b[A-Za-z]\\b"));
    QRegularExpressionMatchIterator iterator = kIsolatedLatinTokenPattern.globalMatch(rendered);
    QList<QPair<int, int>> isolatedRanges;
    QStringList isolatedReplacements;
    while (iterator.hasNext())
    {
        const QRegularExpressionMatch match = iterator.next();
        const QString token = match.captured(0).trimmed();
        if (token.isEmpty())
        {
            continue;
        }

        const QString replacement = renderQuestNameToken(token);
        if (replacement.isEmpty() || !looksArabic(replacement))
        {
            continue;
        }

        isolatedRanges.append(qMakePair(static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedLength())));
        isolatedReplacements.append(replacement);
    }

    for (int index = isolatedRanges.size() - 1; index >= 0; --index)
    {
        rendered.replace(isolatedRanges.at(index).first,
                         isolatedRanges.at(index).second,
                         isolatedReplacements.at(index));
    }

    return Utility::normalizeDisplayText(rendered);
}

QString translateEnglishTitlePhrase(QString phrase)
{
    phrase = cleanedEnglishPhrase(phrase);
    if (phrase.isEmpty())
    {
        return {};
    }

    const QString objectPhrase = translateEnglishObjectPhrase(phrase);
    if (!objectPhrase.isEmpty() && looksArabic(objectPhrase))
    {
        return resolvedQuestTitleForDisplay(objectPhrase);
    }

    static const QHash<QString, QString> directMap{
        {QStringLiteral("revelation"), QStringLiteral("الوحي")},
        {QStringLiteral("beneath"), QStringLiteral("تحت")},
        {QStringLiteral("below"), QStringLiteral("تحت")},
        {QStringLiteral("under"), QStringLiteral("تحت")},
        {QStringLiteral("stars"), QStringLiteral("النجوم")},
        {QStringLiteral("star"), QStringLiteral("النجمة")},
        {QStringLiteral("search"), QStringLiteral("البحث")},
        {QStringLiteral("heart"), QStringLiteral("القلب")},
        {QStringLiteral("dream"), QStringLiteral("الحلم")},
        {QStringLiteral("dreams"), QStringLiteral("الأحلام")},
        {QStringLiteral("memory"), QStringLiteral("الذاكرة")},
        {QStringLiteral("memories"), QStringLiteral("الذكريات")},
        {QStringLiteral("moon"), QStringLiteral("القمر")},
        {QStringLiteral("sun"), QStringLiteral("الشمس")},
        {QStringLiteral("sky"), QStringLiteral("السماء")},
        {QStringLiteral("ceremony"), QStringLiteral("الطقس")},
        {QStringLiteral("house"), QStringLiteral("البيت")},
        {QStringLiteral("truth"), QStringLiteral("الحقيقة")},
        {QStringLiteral("secret"), QStringLiteral("السر")},
        {QStringLiteral("hidden"), QStringLiteral("المخفي")},
        {QStringLiteral("sacred"), QStringLiteral("المقدس")},
        {QStringLiteral("ancient"), QStringLiteral("القديم")},
        {QStringLiteral("of"), QStringLiteral("من")},
        {QStringLiteral("and"), QStringLiteral("و")},
        {QStringLiteral("in"), QStringLiteral("في")},
        {QStringLiteral("on"), QStringLiteral("على")},
        {QStringLiteral("at"), QStringLiteral("في")},
        {QStringLiteral("to"), QStringLiteral("إلى")}
    };

    QStringList renderedTokens;
    const QStringList tokens = phrase.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (const QString &token : tokens)
    {
        QString cleanedToken = token;
        cleanedToken.remove(QRegularExpression(QStringLiteral("^[^\\p{L}\\p{N}]+|[^\\p{L}\\p{N}]+$")));
        if (cleanedToken.isEmpty())
        {
            continue;
        }

        const QString lowered = cleanedToken.toCaseFolded();
        if (lowered == QStringLiteral("the")
            || lowered == QStringLiteral("a")
            || lowered == QStringLiteral("an"))
        {
            continue;
        }
        QString rendered = directMap.value(lowered);
        if (rendered.isEmpty())
        {
            rendered = englishAdjectiveArabic(lowered);
        }
        if (rendered.isEmpty())
        {
            bool knownNoun = false;
            rendered = englishNounArabic(lowered, &knownNoun);
        }
        if (rendered.isEmpty())
        {
            rendered = renderQuestNameToken(cleanedToken);
        }
        if (!rendered.isEmpty())
        {
            renderedTokens.append(rendered);
        }
    }

    return resolvedQuestTitleForDisplay(Utility::normalizeDisplayText(renderedTokens.join(QLatin1Char(' '))));
}

QString fallbackLocationArabic(QString text)
{
    text = Utility::normalizeDisplayText(text);
    if (text.isEmpty())
    {
        return {};
    }
    if (looksArabic(text))
    {
        return text;
    }

    const QStringList segments = text.split(QRegularExpression(QStringLiteral("\\s*,\\s*")), Qt::SkipEmptyParts);
    QStringList renderedSegments;
    for (const QString &segment : segments)
    {
        const QString normalizedSegment = Utility::normalizeDisplayText(segment);
        if (normalizedSegment.isEmpty())
        {
            continue;
        }

        QString renderedSegment = translateEnglishTitlePhrase(normalizedSegment);
        if (renderedSegment.isEmpty() || !looksArabic(renderedSegment))
        {
            QStringList renderedTokens;
            const QStringList tokens = normalizedSegment.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            for (const QString &token : tokens)
            {
                QString cleanedToken = token;
                cleanedToken.remove(QRegularExpression(QStringLiteral("^[^\\p{L}\\p{N}]+|[^\\p{L}\\p{N}]+$")));
                if (cleanedToken.isEmpty())
                {
                    continue;
                }

                const QString lowered = cleanedToken.toCaseFolded();
                if (lowered == QStringLiteral("the")
                    || lowered == QStringLiteral("a")
                    || lowered == QStringLiteral("an")
                    || lowered == QStringLiteral("of")
                    || lowered == QStringLiteral("in")
                    || lowered == QStringLiteral("on")
                    || lowered == QStringLiteral("at")
                    || lowered == QStringLiteral("to")
                    || lowered == QStringLiteral("from"))
                {
                    continue;
                }

                QString renderedToken = englishAdjectiveArabic(lowered);
                if (renderedToken.isEmpty())
                {
                    bool knownNoun = false;
                    renderedToken = englishNounArabic(lowered, &knownNoun);
                }
                if (renderedToken.isEmpty())
                {
                    renderedToken = renderQuestNameToken(cleanedToken);
                }
                if (!renderedToken.isEmpty())
                {
                    renderedTokens.append(renderedToken);
                }
            }
            renderedSegment = Utility::normalizeDisplayText(renderedTokens.join(QLatin1Char(' ')));
        }

        if (!renderedSegment.isEmpty() && looksArabic(renderedSegment))
        {
            renderedSegments.append(renderedSegment);
        }
    }

    return Utility::normalizeDisplayText(renderedSegments.join(QStringLiteral("، ")));
}

QString fallbackQuestTitleArabic(const QString &sourceTitle)
{
    const QString normalizedSource = Utility::normalizeDisplayText(sourceTitle);
    if (normalizedSource.isEmpty())
    {
        return {};
    }
    if (looksArabic(normalizedSource))
    {
        return resolvedQuestTitleForDisplay(normalizedSource);
    }

    const QString translatedTitle = translateEnglishTitlePhrase(normalizedSource);
    if (!translatedTitle.isEmpty() && looksArabic(translatedTitle))
    {
        return translatedTitle;
    }

    const QString transliteratedTitle = renderQuestNameToken(normalizedSource);
    return looksArabic(transliteratedTitle)
        ? resolvedQuestTitleForDisplay(transliteratedTitle)
        : QString();
}

LocalObjectiveTranslation buildLocalObjectiveTranslation(const QString &objectiveText,
                                                        const QString &locationText)
{
    LocalObjectiveTranslation translation;
    const QString normalizedObjective = Utility::normalizeDisplayText(objectiveText);
    const QString normalizedLocation = Utility::normalizeDisplayText(locationText);
    if (normalizedObjective.isEmpty() || looksArabic(normalizedObjective))
    {
        return translation;
    }

    struct Pattern
    {
        QRegularExpression regex;
        QString actionKey;
        QString verbArabic;
        QString focusTemplate;
        QString nextTemplateWithLocation;
        QString nextTemplateNoLocation;
    };

    const QList<Pattern> patterns{
        {QRegularExpression(QStringLiteral("^(?:go|head|reach|travel|proceed|visit)\\s+(?:to\\s+)?(.+?)\\s+and\\s+(?:talk|speak)\\s+(?:to|with)\\s+(.+)$"),
                            QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_go_talk"),
         QStringLiteral("اذهب إلى"),
         QStringLiteral("المطلوب الآن هو التوجه إلى %1 ثم التحدث إلى %2 لإكمال هذه المرحلة."),
         QStringLiteral("اتجه إلى %1 ثم ابدأ الحوار مع %2."),
         QStringLiteral("اتجه إلى %1 ثم تحدث إلى %2.")},
        {QRegularExpression(QStringLiteral("^(?:go|head|reach|travel|proceed|visit)\\s+(?:to\\s+)?(.+?)\\s+and\\s+meet\\s+(.+)$"),
                            QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_go_meet"),
         QStringLiteral("اذهب إلى"),
         QStringLiteral("المطلوب الآن هو التوجه إلى %1 ثم مقابلة %2 لإكمال هذه المرحلة."),
         QStringLiteral("اتجه إلى %1 ثم قابل %2."),
         QStringLiteral("اتجه إلى %1 ثم قابل %2.")},
        {QRegularExpression(QStringLiteral("^(?:collect|gather|pick up|obtain|get)\\s+(.+?)\\s+from\\s+(.+)$"),
                            QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_collect_from"),
         QStringLiteral("اجمع"),
         QStringLiteral("المطلوب الآن هو جمع %1 من %2 لإكمال هذه المرحلة."),
         QStringLiteral("اتجه إلى %2 وابحث عن %1 حتى يكتمل المطلوب."),
         QStringLiteral("ابحث عن %1 واجمعه لإكمال هذه المرحلة.")},
        {QRegularExpression(QStringLiteral("^(?:talk|speak)\\s+(?:to|with)\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_talk"),
         QStringLiteral("تحدث إلى"),
         QStringLiteral("المطلوب الآن هو التحدث مع %1 لمتابعة هذه المرحلة."),
         QStringLiteral("توجه إلى %1 وابدأ الحوار مع %2."),
         QStringLiteral("ابدأ بالحوار مع %1.")},
        {QRegularExpression(QStringLiteral("^meet\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_meet"),
         QStringLiteral("قابل"),
         QStringLiteral("المطلوب الآن هو مقابلة %1 لمتابعة هذه المرحلة."),
         QStringLiteral("توجه إلى %1 وقابل %2."),
         QStringLiteral("ابدأ بمقابلة %1.")},
        {QRegularExpression(QStringLiteral("^(?:go|head|reach|travel|proceed|visit)\\s+(?:to\\s+)?(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_go"),
         QStringLiteral("توجه إلى"),
         QStringLiteral("المطلوب الآن هو الوصول إلى %1 لمواصلة التقدم."),
         QStringLiteral("ابدأ بالتحرك إلى %1."),
         QStringLiteral("توجه مباشرة إلى %1.")},
        {QRegularExpression(QStringLiteral("^return\\s+to\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_return"),
         QStringLiteral("عد إلى"),
         QStringLiteral("المطلوب الآن هو العودة إلى %1 لإكمال هذه المرحلة."),
         QStringLiteral("عد إلى %1 وأكمل التفاعل هناك."),
         QStringLiteral("عد إلى %1.")},
        {QRegularExpression(QStringLiteral("^report\\s+to\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_return"),
         QStringLiteral("أبلغ"),
         QStringLiteral("المطلوب الآن هو إبلاغ %1 بما أنجزته لمتابعة المهمة."),
         QStringLiteral("توجه إلى %1 وقدّم له التحديث المطلوب."),
         QStringLiteral("أبلغ %1 بما أنجزته.")},
        {QRegularExpression(QStringLiteral("^(?:collect|gather|pick up|obtain|get)\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_collect"),
         QStringLiteral("اجمع"),
         QStringLiteral("المطلوب الآن هو جمع %1 لإكمال هذه المرحلة."),
         QStringLiteral("ابدأ بالبحث عن %1 في %2 حتى يكتمل التقدم المطلوب."),
         QStringLiteral("ابدأ بالبحث عن %1 وتابع التقدم حتى يكتمل المطلوب.")},
        {QRegularExpression(QStringLiteral("^bring\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_bring"),
         QStringLiteral("أحضر"),
         QStringLiteral("المطلوب الآن هو إحضار %1 لإكمال هذه المرحلة."),
         QStringLiteral("ابحث عن %1 في %2 ثم أكمل المهمة."),
         QStringLiteral("ابدأ بالحصول على %1.")},
        {QRegularExpression(QStringLiteral("^deliver\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_deliver"),
         QStringLiteral("سلّم"),
         QStringLiteral("المطلوب الآن هو تسليم %1 إلى الجهة المطلوبة."),
         QStringLiteral("توجه إلى %2 وسلّم %1 هناك."),
         QStringLiteral("سلّم %1 إلى الجهة المطلوبة.")},
        {QRegularExpression(QStringLiteral("^use\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_use"),
         QStringLiteral("استخدم"),
         QStringLiteral("المطلوب الآن هو استخدام %1 في هذه المرحلة."),
         QStringLiteral("توجه إلى %2 واستخدم %1 هناك."),
         QStringLiteral("استخدم %1 في المكان المناسب.")},
        {QRegularExpression(QStringLiteral("^open\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_open"),
         QStringLiteral("افتح"),
         QStringLiteral("المطلوب الآن هو فتح %1 لمتابعة المهمة."),
         QStringLiteral("توجه إلى %2 وافتح %1."),
         QStringLiteral("افتح %1 لمتابعة المهمة.")},
        {QRegularExpression(QStringLiteral("^(?:activate|turn on)\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_activate"),
         QStringLiteral("فعّل"),
         QStringLiteral("المطلوب الآن هو تفعيل %1 لمتابعة هذه المرحلة."),
         QStringLiteral("توجه إلى %2 وفعّل %1."),
         QStringLiteral("فعّل %1 لمتابعة المهمة.")},
        {QRegularExpression(QStringLiteral("^(?:investigate|inspect|examine|check)\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_investigate"),
         QStringLiteral("تحقق من"),
         QStringLiteral("المطلوب الآن هو التحقق من %1 لمعرفة ما يلزم بعد ذلك."),
         QStringLiteral("توجه إلى %2 وتحقق من %1."),
         QStringLiteral("تحقق من %1 لمتابعة المهمة.")},
        {QRegularExpression(QStringLiteral("^explore\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_explore"),
         QStringLiteral("استكشف"),
         QStringLiteral("المطلوب الآن هو استكشاف %1 لمتابعة التقدم."),
         QStringLiteral("ابدأ باستكشاف %2 مع التركيز على %1."),
         QStringLiteral("استكشف %1 لمتابعة المهمة.")},
        {QRegularExpression(QStringLiteral("^(?:defeat|kill|slay|eliminate|destroy)\\s+(.+)$"), QRegularExpression::CaseInsensitiveOption),
         QStringLiteral("act_defeat"),
         QStringLiteral("اهزم"),
         QStringLiteral("المطلوب الآن هو هزيمة %1 لإكمال هذه المرحلة."),
         QStringLiteral("توجه إلى %2 واستعد لمواجهة %1."),
         QStringLiteral("ابدأ بمواجهة %1.")},
    };

    for (const Pattern &pattern : patterns)
    {
        const QRegularExpressionMatch match = pattern.regex.match(normalizedObjective);
        if (!match.hasMatch())
        {
            continue;
        }

        translation.translated = true;
        translation.actionKey = pattern.actionKey;
        const QString targetSource = cleanedEnglishPhrase(match.captured(1));
        QString targetArabic = translateEnglishObjectPhrase(targetSource);
        if (targetArabic.isEmpty())
        {
            targetArabic = targetSource;
        }

        if (match.lastCapturedIndex() >= 2)
        {
            const QString secondSource = cleanedEnglishPhrase(match.captured(2));
            QString secondArabic = translateEnglishObjectPhrase(secondSource);
            if (secondArabic.isEmpty())
            {
                secondArabic = secondSource;
            }
            translation.objectiveArabic = ensureTerminalPunctuation(
                QStringLiteral("%1 %2 و%3 %4")
                    .arg(pattern.verbArabic, targetArabic, QStringLiteral("تحدث إلى"), secondArabic)
                    .trimmed());
            if (pattern.actionKey == QStringLiteral("act_go_meet"))
            {
                translation.objectiveArabic = ensureTerminalPunctuation(
                    QStringLiteral("%1 %2 و%3 %4")
                        .arg(pattern.verbArabic, targetArabic, QStringLiteral("قابل"), secondArabic)
                        .trimmed());
            }
            if (pattern.actionKey == QStringLiteral("act_collect_from"))
            {
                translation.objectiveArabic = ensureTerminalPunctuation(
                    QStringLiteral("%1 %2 من %3").arg(pattern.verbArabic, targetArabic, secondArabic).trimmed());
            }
            translation.focusArabic = ensureTerminalPunctuation(pattern.focusTemplate.arg(targetArabic, secondArabic));
            translation.nextStepArabic = ensureTerminalPunctuation(
                pattern.actionKey == QStringLiteral("act_collect_from")
                    ? pattern.nextTemplateWithLocation.arg(targetArabic, secondArabic)
                    : pattern.nextTemplateNoLocation.arg(targetArabic, secondArabic));
            return translation;
        }

        translation.objectiveArabic = ensureTerminalPunctuation(QStringLiteral("%1 %2").arg(pattern.verbArabic, targetArabic).trimmed());
        translation.focusArabic = ensureTerminalPunctuation(pattern.focusTemplate.arg(targetArabic));
        translation.nextStepArabic = ensureTerminalPunctuation(
            !normalizedLocation.isEmpty() && pattern.nextTemplateWithLocation.contains(QStringLiteral("%2"))
                ? pattern.nextTemplateWithLocation.arg(targetArabic, normalizedLocation)
                : !normalizedLocation.isEmpty() && pattern.nextTemplateWithLocation.contains(QStringLiteral("%1")) && !pattern.nextTemplateWithLocation.contains(QStringLiteral("%2"))
                    ? pattern.nextTemplateWithLocation.arg(normalizedLocation)
                    : pattern.nextTemplateNoLocation.arg(targetArabic));
        return translation;
    }

    static const QHash<QString, QString> genericVerbMap{
        {QStringLiteral("collect"), QStringLiteral("اجمع")},
        {QStringLiteral("gather"), QStringLiteral("اجمع")},
        {QStringLiteral("find"), QStringLiteral("اعثر على")},
        {QStringLiteral("talk"), QStringLiteral("تحدث مع")},
        {QStringLiteral("speak"), QStringLiteral("تحدث مع")},
        {QStringLiteral("meet"), QStringLiteral("قابل")},
        {QStringLiteral("go"), QStringLiteral("توجه إلى")},
        {QStringLiteral("reach"), QStringLiteral("توجه إلى")},
        {QStringLiteral("return"), QStringLiteral("عد إلى")},
        {QStringLiteral("deliver"), QStringLiteral("سلّم")},
        {QStringLiteral("use"), QStringLiteral("استخدم")},
        {QStringLiteral("open"), QStringLiteral("افتح")},
        {QStringLiteral("activate"), QStringLiteral("فعّل")},
        {QStringLiteral("investigate"), QStringLiteral("تحقق من")},
        {QStringLiteral("explore"), QStringLiteral("استكشف")},
        {QStringLiteral("defeat"), QStringLiteral("اهزم")},
        {QStringLiteral("destroy"), QStringLiteral("دمّر")}
    };

    const QStringList tokens = normalizedObjective.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (!tokens.isEmpty())
    {
        const QString verbArabic = genericVerbMap.value(tokens.front().toCaseFolded());
        const QString targetArabic = translateEnglishObjectPhrase(tokens.mid(1).join(QLatin1Char(' ')));
        if (!verbArabic.isEmpty() && !targetArabic.isEmpty())
        {
            translation.translated = true;
            translation.objectiveArabic = ensureTerminalPunctuation(QStringLiteral("%1 %2").arg(verbArabic, targetArabic));
            translation.focusArabic = ensureTerminalPunctuation(
                QStringLiteral("المطلوب الآن هو %1 %2 لإكمال التقدم الحالي.").arg(verbArabic, targetArabic));
            translation.nextStepArabic = normalizedLocation.isEmpty()
                ? ensureTerminalPunctuation(QStringLiteral("ابدأ بهذه الخطوة الآن: %1 %2").arg(verbArabic, targetArabic))
                : ensureTerminalPunctuation(QStringLiteral("توجه إلى %1 ثم نفّذ الخطوة الحالية: %2 %3").arg(normalizedLocation,
                                                                                                             verbArabic,
                                                                                                             targetArabic));
        }
    }

    return translation;
}

QString normalizedCleanArabic(QString text)
{
    text = Utility::normalizeDisplayText(text);
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    text = renderLatinNamesInArabicText(text);
    return ArabicGrammarGuard::fixArabicAgreement(text.trimmed());
}

QStringList latinWordTokens(const QString &text)
{
    QStringList tokens;
    static const QRegularExpression kLatinWordPattern(QStringLiteral("\\b[A-Za-z][A-Za-z'\\-]{1,}\\b"));
    auto iterator = kLatinWordPattern.globalMatch(text);
    while (iterator.hasNext())
    {
        const QString token = iterator.next().captured(0).trimmed();
        if (!token.isEmpty())
        {
            tokens.append(token);
        }
    }
    return uniqueList(tokens);
}

bool tokenLooksSafeProperName(const QString &token)
{
    if (token.isEmpty())
    {
        return false;
    }
    if (token == token.toUpper() && token.size() <= 4)
    {
        return true;
    }
    return token.front().isUpper();
}

bool sectionContainsActionableEnglishLeak(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const QStringList latinTokensInSection = latinWordTokens(normalized);
    if (latinTokensInSection.isEmpty())
    {
        return false;
    }

    for (const QString &token : latinTokensInSection)
    {
        if (!tokenLooksSafeProperName(token))
        {
            return true;
        }
    }

    return false;
}

bool sectionsDuplicateMeaningfully(const QString &left, const QString &right)
{
    const QString normalizedLeft = normalizedComparable(left);
    const QString normalizedRight = normalizedComparable(right);
    if (normalizedLeft.isEmpty() || normalizedRight.isEmpty())
    {
        return false;
    }
    if (QuestObjectiveExtractor::looksEquivalent(normalizedLeft, normalizedRight)
        || normalizedLeft == normalizedRight)
    {
        return true;
    }

    const QString &shorter = normalizedLeft.size() <= normalizedRight.size() ? normalizedLeft : normalizedRight;
    const QString &longer = normalizedLeft.size() <= normalizedRight.size() ? normalizedRight : normalizedLeft;
    const int shorterWordCount = Utility::normalizeDisplayText(shorter)
                                     .split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)
                                     .size();
    return shorterWordCount >= 5 && shorter.size() >= 24 && longer.contains(shorter);
}

QString cleanSectionText(QuestHelpSectionRole role,
                         QString text,
                         const QuestHelpRequest &request,
                         const QString &locationArabic)
{
    text = normalizedCleanArabic(text);
    if (text.isEmpty())
    {
        return {};
    }

    const LocalObjectiveTranslation localObjective =
        buildLocalObjectiveTranslation(request.objectiveText, locationArabic);

    if (role == QuestHelpSectionRole::Title)
    {
        return resolvedQuestTitleForDisplay(text);
    }

    if (sectionContainsActionableEnglishLeak(text))
    {
        if (role == QuestHelpSectionRole::Objective && !localObjective.objectiveArabic.isEmpty())
        {
            return localObjective.objectiveArabic;
        }
        if (role == QuestHelpSectionRole::BriefContext && !localObjective.focusArabic.isEmpty())
        {
            return localObjective.focusArabic;
        }
        if (role == QuestHelpSectionRole::NextStep && !localObjective.nextStepArabic.isEmpty())
        {
            return localObjective.nextStepArabic;
        }
        return {};
    }

    return text;
}

QString cleanLocationField(QString text)
{
    text = normalizedCleanArabic(text);
    if (text.isEmpty())
    {
        return {};
    }
    if (looksArabic(text))
    {
        return text;
    }
    const QString fallbackArabic = fallbackLocationArabic(text);
    if (!fallbackArabic.isEmpty() && looksArabic(fallbackArabic))
    {
        return fallbackArabic;
    }
    if (!sectionContainsActionableEnglishLeak(text))
    {
        return text;
    }

    QStringList safeTokens;
    for (const QString &token : latinWordTokens(text))
    {
        if (tokenLooksSafeProperName(token))
        {
            safeTokens.append(token);
        }
    }
    return safeTokens.join(QLatin1Char(' ')).trimmed();
}

QString cleanDescriptionField(QString text)
{
    text = normalizedCleanArabic(text);
    if (text.isEmpty())
    {
        return {};
    }
    if (looksArabic(text))
    {
        return text;
    }
    return sectionContainsActionableEnglishLeak(text) ? QString() : text;
}

QString buildFallbackBriefContext(const QString &objectiveText,
                                  const QString &descriptionText,
                                  const QString &locationText,
                                  const QString &sourceObjectiveText = QString())
{
    const QString normalizedObjectiveArabic = Utility::normalizeDisplayText(objectiveText);
    const QString comparableObjectiveArabic = normalizedComparable(normalizedObjectiveArabic);
    const QString objectiveSource = Utility::normalizeDisplayText(
        sourceObjectiveText.trimmed().isEmpty() ? objectiveText : sourceObjectiveText);
    const QString normalizedDescription = Utility::normalizeDisplayText(descriptionText);
    const LocalObjectiveTranslation local = buildLocalObjectiveTranslation(objectiveSource, locationText);
    if (looksArabic(normalizedObjectiveArabic))
    {
        struct ArabicBriefPattern
        {
            QRegularExpression regex;
            QString templateText;
        };

        static const QList<ArabicBriefPattern> kArabicBriefPatterns{
            {QRegularExpression(QStringLiteral("^(?:اذهب|اتجه|توجه|عد) إلى\\s+(.+)$")), QStringLiteral("الخطوة الحالية تقودك إلى %1 لمتابعة أحداث المهمة.")},
            {QRegularExpression(QStringLiteral("^(?:تحدث|تكلم) إلى\\s+(.+)$")), QStringLiteral("المطلوب هنا هو التحدث إلى %1 للحصول على ما يدفع المهمة إلى الأمام.")},
            {QRegularExpression(QStringLiteral("^(?:قابل|التق(?:ي)?(?:\\s+ب)?)\\s+(.+)$")), QStringLiteral("هذه المرحلة تعتمد على مقابلة %1 لفهم ما سيحدث بعد ذلك.")},
            {QRegularExpression(QStringLiteral("^(?:استكشف|تحقق من|افحص)\\s+(.+)$")), QStringLiteral("ركّز الآن على %1 لأن هذه المرحلة تكشف لك ما تحتاجه لمتابعة المهمة.")},
            {QRegularExpression(QStringLiteral("^(?:اهزم|دمّر|فعّل|استخدم|افتح|اجمع|أحضر|سلّم)\\s+(.+)$")), QStringLiteral("نفّذ هذه الخطوة مع %1 حتى تنتقل المهمة إلى مرحلتها التالية.")}
        };
        for (const ArabicBriefPattern &pattern : kArabicBriefPatterns)
        {
            const QRegularExpressionMatch match = pattern.regex.match(comparableObjectiveArabic);
            if (!match.hasMatch())
            {
                continue;
            }

            const QString target = Utility::normalizeDisplayText(match.captured(1));
            if (target.isEmpty())
            {
                continue;
            }

            const QString brief = ensureTerminalPunctuation(pattern.templateText.arg(target));
            if (!sectionsDuplicateMeaningfully(normalizedObjectiveArabic, brief)
                && !containsLowInformationQuestTemplate(brief))
            {
                return brief;
            }
        }
    }
    if (!local.nextStepArabic.isEmpty()
        && !containsLowInformationQuestTemplate(local.nextStepArabic)
        && !sectionsDuplicateMeaningfully(objectiveText, local.nextStepArabic))
    {
        return local.nextStepArabic;
    }
    if (!local.focusArabic.isEmpty() && !containsLowInformationQuestTemplate(local.focusArabic))
    {
        return local.focusArabic;
    }
    if (!normalizedDescription.isEmpty()
        && looksArabic(normalizedDescription)
        && !isMeaninglessRestatement(normalizedDescription, objectiveText)
        && !containsBannedQuestHelpPhrase(normalizedDescription))
    {
        return trimmedSentence(normalizedDescription, 16);
    }
    return {};
}

QString buildFallbackNextStep(const QString &objectiveText,
                              const QString &locationText)
{
    const QString normalizedObjective = Utility::normalizeDisplayText(objectiveText);
    const QString normalizedLocation = Utility::normalizeDisplayText(locationText);
    if (normalizedObjective.isEmpty())
    {
        return {};
    }

    const LocalObjectiveTranslation local = buildLocalObjectiveTranslation(normalizedObjective, normalizedLocation);
    if (!local.nextStepArabic.isEmpty() && !containsLowInformationQuestTemplate(local.nextStepArabic))
    {
        return local.nextStepArabic;
    }

    const QSet<QString> actions = actionConceptsForText(normalizedObjective);
    if (!normalizedLocation.isEmpty())
    {
        if (actionConceptsContain(actions, QStringLiteral("act_talk"))
            || actionConceptsContain(actions, QStringLiteral("act_meet")))
        {
            return ensureTerminalPunctuation(QStringLiteral("توجه إلى %1 وابدأ الحوار هناك").arg(normalizedLocation));
        }
        if (actionConceptsContain(actions, QStringLiteral("act_collect"))
            || actionConceptsContain(actions, QStringLiteral("act_obtain"))
            || actionConceptsContain(actions, QStringLiteral("act_bring"))
            || actionConceptsContain(actions, QStringLiteral("act_deliver")))
        {
            return ensureTerminalPunctuation(QStringLiteral("توجه إلى %1 وابدأ التعامل مع المطلوب هناك").arg(normalizedLocation));
        }
        if (actionConceptsContain(actions, QStringLiteral("act_defeat"))
            || actionConceptsContain(actions, QStringLiteral("act_destroy")))
        {
            return ensureTerminalPunctuation(QStringLiteral("توجه إلى %1 واستعد للمواجهة هناك").arg(normalizedLocation));
        }
        if (actionConceptsContain(actions, QStringLiteral("act_go"))
            || actionConceptsContain(actions, QStringLiteral("act_enter"))
            || actionConceptsContain(actions, QStringLiteral("act_explore"))
            || actionConceptsContain(actions, QStringLiteral("act_return")))
        {
            return ensureTerminalPunctuation(QStringLiteral("توجه إلى %1 وابدأ هذه المرحلة هناك").arg(normalizedLocation));
        }
        return {};
    }

    return {};
}

QString buildStructuredText(const QuestExplanationGrounding::StructuredExplanation &explanation)
{
    QStringList sections;
    const auto appendSection = [&sections](const QString &heading, const QString &body) {
        const QString normalizedBody = Utility::normalizeDisplayText(body);
        if (!normalizedBody.isEmpty())
        {
            sections.append(QStringLiteral("%1:\n%2").arg(heading, normalizedBody));
        }
    };

    appendSection(QStringLiteral("عنوان المهمة"), explanation.questTitleArabic);
    appendSection(QStringLiteral("الهدف الحالي"), explanation.currentObjectiveArabic);
    appendSection(QStringLiteral("وصف المهمة"), explanation.descriptionArabic);
    appendSection(QStringLiteral("شرح مختصر"), explanation.shortExplanationArabic);
    return sections.join(QStringLiteral("\n\n"));
}

int scoreStructuredExplanation(const QuestExplanationGrounding::StructuredExplanation &explanation,
                               QStringList *qualityFlags)
{
    int score = 100;
    auto addSignal = [&](const QString &signal, const int penalty) {
        score -= penalty;
        if (qualityFlags != nullptr && !signal.isEmpty())
        {
            qualityFlags->append(signal);
        }
    };

    if (explanation.questTitleArabic.isEmpty())
    {
        addSignal(QStringLiteral("title_missing_or_suppressed"), 12);
    }
    if (titleLooksIncomplete(explanation.questTitleArabic))
    {
        addSignal(QStringLiteral("title_incomplete"), 24);
    }
    if (explanation.currentObjectiveArabic.isEmpty())
    {
        addSignal(QStringLiteral("objective_missing"), 34);
    }
    else if (sectionContainsActionableEnglishLeak(explanation.currentObjectiveArabic))
    {
        addSignal(QStringLiteral("objective_actionable_english_leak"), 30);
    }
    if (explanation.descriptionArabic.isEmpty())
    {
        addSignal(QStringLiteral("description_missing"), 34);
    }
    else if (sectionContainsActionableEnglishLeak(explanation.descriptionArabic))
    {
        addSignal(QStringLiteral("description_actionable_english_leak"), 26);
    }
    if (explanation.shortExplanationArabic.isEmpty())
    {
        addSignal(QStringLiteral("short_explanation_missing"), 6);
    }
    else if (sectionContainsActionableEnglishLeak(explanation.shortExplanationArabic))
    {
        addSignal(QStringLiteral("short_explanation_actionable_english_leak"), 24);
    }
    if (sectionsDuplicateMeaningfully(explanation.currentObjectiveArabic, explanation.shortExplanationArabic))
    {
        addSignal(QStringLiteral("short_explanation_duplicates_objective"), 14);
    }
    if (sectionsDuplicateMeaningfully(explanation.descriptionArabic, explanation.shortExplanationArabic))
    {
        addSignal(QStringLiteral("short_explanation_duplicates_description"), 18);
    }
    if (!explanation.shortExplanationArabic.isEmpty()
        && (explanation.shortExplanationArabic.startsWith(QStringLiteral("المهمة تركز"))
            || explanation.shortExplanationArabic.startsWith(QStringLiteral("المهمة تعتمد"))
            || explanation.shortExplanationArabic.startsWith(QStringLiteral("المهمة تتطلب"))
            || containsLowInformationQuestTemplate(explanation.shortExplanationArabic)))
    {
        addSignal(QStringLiteral("short_explanation_generic"), 18);
    }

    return qMax(0, score);
}

} // namespace

QuestExplanationGrounding::ValidationResult QuestExplanationGrounding::validateAndBuild(const QuestHelpRequest &request,
                                                                                        const QString &questTitleArabic,
                                                                                        const QString &currentObjectiveArabic,
                                                                                        const QString &locationArabic,
                                                                                        const QString &descriptionArabic,
                                                                                        const QString &shortExplanationArabic,
                                                                                        const QString &qualityTier)
{
    ValidationResult result;
    QString reason;
    QString sanitizedTitleArabic = normalizedCleanArabic(questTitleArabic);
    QString sanitizedObjectiveArabic = normalizedCleanArabic(currentObjectiveArabic);
    QString sanitizedLocationArabic = normalizedCleanArabic(locationArabic);
    QString sanitizedDescriptionArabic = normalizedCleanArabic(descriptionArabic);
    QString sanitizedShortExplanationArabic = normalizedCleanArabic(shortExplanationArabic);
    const QString tierHint = qualityTier.trimmed().toCaseFolded();

    sanitizedTitleArabic = cleanSectionText(QuestHelpSectionRole::Title,
                                            sanitizedTitleArabic,
                                            request,
                                            sanitizedLocationArabic);
    sanitizedObjectiveArabic = cleanSectionText(QuestHelpSectionRole::Objective,
                                                sanitizedObjectiveArabic,
                                                request,
                                                sanitizedLocationArabic);
    sanitizedShortExplanationArabic = cleanSectionText(QuestHelpSectionRole::BriefContext,
                                                       sanitizedShortExplanationArabic,
                                                       request,
                                                       sanitizedLocationArabic);

    if (!validateField(request.questTitle, sanitizedTitleArabic, QuestFieldRole::Title, &reason))
    {
        sanitizedTitleArabic.clear();
        result.degradedSections.append(QStringLiteral("quest_title_ar"));
    }
    if (!validateField(request.objectiveText, sanitizedObjectiveArabic, QuestFieldRole::Objective, &reason))
    {
        sanitizedObjectiveArabic.clear();
        result.degradedSections.append(QStringLiteral("current_objective_ar"));
    }
    else if (containsBannedQuestHelpPhrase(sanitizedObjectiveArabic)
             || hasSuspiciousLatinBlend(sanitizedObjectiveArabic, request.objectiveText))
    {
        sanitizedObjectiveArabic.clear();
        result.degradedSections.append(QStringLiteral("current_objective_ar"));
    }
    validateOptionalFieldOrClear(request.locationText,
                                 &sanitizedLocationArabic,
                                 QuestFieldRole::Location,
                                 &result.degradedSections,
                                 QStringLiteral("location_ar"));
    validateOptionalFieldOrClear(request.descriptionText,
                                 &sanitizedDescriptionArabic,
                                 QuestFieldRole::Description,
                                 &result.degradedSections,
                                 QStringLiteral("description_ar"));

    const QString combinedSource = QStringList{
        Utility::normalizeDisplayText(request.questTitle),
        Utility::normalizeDisplayText(request.objectiveText),
        Utility::normalizeDisplayText(request.locationText),
        Utility::normalizeDisplayText(request.descriptionText)
    }.join(QStringLiteral("\n"));
    const QString combinedArabic = QStringList{
        sanitizedTitleArabic,
        sanitizedObjectiveArabic,
        sanitizedLocationArabic,
        sanitizedDescriptionArabic
    }.join(QStringLiteral("\n"));
    if (!combinedArabic.trimmed().isEmpty())
    {
        QStringList ocrTokens;
        QStringList explanationTokens;
        QStringList unsupportedTokens;
        if (!isSemanticallyGrounded(combinedSource, combinedArabic, &ocrTokens, &explanationTokens, &unsupportedTokens))
        {
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("grounding_fail requestId='%1' ocr_tokens='[%2]' explanation_tokens='[%3]' unsupported_tokens='[%4]'")
                           .arg(request.requestId,
                                ocrTokens.join(QStringLiteral(", ")),
                                explanationTokens.join(QStringLiteral(", ")),
                                unsupportedTokens.join(QStringLiteral(", "))));
            result.rejectionReason = QStringLiteral("semantic_grounding_failed");
            return result;
        }
    }

    const QString explanationSource = QStringList{
        Utility::normalizeDisplayText(request.questTitle),
        Utility::normalizeDisplayText(request.objectiveText),
        Utility::normalizeDisplayText(request.locationText),
        Utility::normalizeDisplayText(request.descriptionText)
    }.join(QStringLiteral("\n"));

    if (!validateExplanationSection(explanationSource, sanitizedShortExplanationArabic, false, 28, &reason)
        || sectionFailsQualityGate(sanitizedShortExplanationArabic,
                                   explanationSource,
                                   sanitizedTitleArabic.isEmpty() ? request.questTitle : sanitizedTitleArabic,
                                   sanitizedObjectiveArabic.isEmpty() ? request.objectiveText : sanitizedObjectiveArabic,
                                   true,
                                   &reason))
    {
        if (!sanitizedShortExplanationArabic.isEmpty())
        {
            result.degradedSections.append(QStringLiteral("short_explanation_ar"));
        }
        sanitizedShortExplanationArabic.clear();
    }

    StructuredExplanation explanation;
    explanation.questTitleArabic = normalizedCleanArabic(
        sanitizedTitleArabic.isEmpty()
            ? fallbackQuestTitleArabic(request.questTitle)
            : resolvedQuestTitleForDisplay(sanitizedTitleArabic));
    explanation.currentObjectiveArabic = normalizedCleanArabic(
        sanitizedObjectiveArabic.isEmpty() ? QString() : sanitizedObjectiveArabic);
    explanation.locationArabic = cleanLocationField(
        sanitizedLocationArabic.isEmpty() ? request.locationText : sanitizedLocationArabic);
    explanation.descriptionArabic = cleanDescriptionField(
        sanitizedDescriptionArabic.isEmpty() && looksArabic(request.descriptionText)
            ? request.descriptionText
            : sanitizedDescriptionArabic);

    const LocalObjectiveTranslation localObjective =
        buildLocalObjectiveTranslation(request.objectiveText, explanation.locationArabic);
    const auto preferredLocalBrief = [&]() -> QString {
        if (!localObjective.nextStepArabic.isEmpty()
            && !containsLowInformationQuestTemplate(localObjective.nextStepArabic)
            && !sectionsDuplicateMeaningfully(explanation.currentObjectiveArabic, localObjective.nextStepArabic))
        {
            return localObjective.nextStepArabic;
        }
        if (!localObjective.focusArabic.isEmpty() && !containsLowInformationQuestTemplate(localObjective.focusArabic))
        {
            return localObjective.focusArabic;
        }
        return {};
    };
    if (explanation.currentObjectiveArabic.isEmpty() && localObjective.translated)
    {
        explanation.currentObjectiveArabic = localObjective.objectiveArabic;
        result.degradedSections.append(QStringLiteral("current_objective_ar"));
    }

    explanation.shortExplanationArabic = sanitizedShortExplanationArabic.isEmpty()
        ? QString()
        : ensureTerminalPunctuation(normalizedCleanArabic(sanitizedShortExplanationArabic));
    explanation.briefContextArabic = explanation.shortExplanationArabic;
    explanation.nextStepArabic.clear();

    const QString fallbackBrief = buildFallbackBriefContext(explanation.currentObjectiveArabic,
                                                            explanation.descriptionArabic,
                                                            explanation.locationArabic,
                                                            request.objectiveText);
    const QString resolvedFallbackBrief = !fallbackBrief.isEmpty() ? fallbackBrief : preferredLocalBrief();
    if (explanation.shortExplanationArabic.isEmpty() && !resolvedFallbackBrief.isEmpty())
    {
        explanation.shortExplanationArabic = resolvedFallbackBrief;
        explanation.briefContextArabic = resolvedFallbackBrief;
        result.degradedSections.append(QStringLiteral("short_explanation_ar"));
    }

    const bool hasRenderableContent = !explanation.questTitleArabic.isEmpty()
        || !explanation.currentObjectiveArabic.isEmpty()
        || !explanation.locationArabic.isEmpty()
        || !explanation.descriptionArabic.isEmpty();
    if (!hasRenderableContent)
    {
        result.rejectionReason = QStringLiteral("hard_fail_snapshot_too_weak");
        return result;
    }

    if (!explanation.currentObjectiveArabic.isEmpty()
        && !explanation.descriptionArabic.isEmpty()
        && !explanation.shortExplanationArabic.isEmpty()
        && tierHint != QStringLiteral("tier_c"))
    {
        explanation.qualityTier = QuestHelpQualityTier::TierA;
    }
    else if (!explanation.currentObjectiveArabic.isEmpty()
             && !explanation.descriptionArabic.isEmpty())
    {
        explanation.qualityTier = QuestHelpQualityTier::TierB;
    }
    else
    {
        explanation.qualityTier = QuestHelpQualityTier::TierC;
    }

    result.qualityScore = scoreStructuredExplanation(explanation, &result.qualitySignals);
    if (result.qualityScore < 68)
    {
        explanation.qualityTier = QuestHelpQualityTier::TierC;
        explanation.shortExplanationArabic.clear();
        explanation.briefContextArabic.clear();
    }
    else if (result.qualityScore < 84 && explanation.qualityTier == QuestHelpQualityTier::TierA)
    {
        explanation.qualityTier = QuestHelpQualityTier::TierB;
        if (sectionsDuplicateMeaningfully(explanation.currentObjectiveArabic, explanation.shortExplanationArabic)
            || sectionsDuplicateMeaningfully(explanation.descriptionArabic, explanation.shortExplanationArabic)
            || sectionContainsActionableEnglishLeak(explanation.shortExplanationArabic))
        {
            explanation.shortExplanationArabic.clear();
            explanation.briefContextArabic.clear();
        }
    }

    if (explanation.shortExplanationArabic.isEmpty())
    {
        const QString recoveredBrief = buildFallbackBriefContext(explanation.currentObjectiveArabic,
                                                                 explanation.descriptionArabic,
                                                                 explanation.locationArabic,
                                                                 request.objectiveText);
        const QString resolvedRecoveredBrief = !recoveredBrief.isEmpty() ? recoveredBrief : preferredLocalBrief();
        if (!resolvedRecoveredBrief.isEmpty()
            && !containsLowInformationQuestTemplate(resolvedRecoveredBrief)
            && !sectionsDuplicateMeaningfully(explanation.currentObjectiveArabic, resolvedRecoveredBrief))
        {
            if (sectionsDuplicateMeaningfully(explanation.descriptionArabic, resolvedRecoveredBrief))
            {
                explanation.shortExplanationArabic.clear();
                explanation.briefContextArabic.clear();
            }
            else
            {
                explanation.shortExplanationArabic = resolvedRecoveredBrief;
                explanation.briefContextArabic = resolvedRecoveredBrief;
                if (!explanation.currentObjectiveArabic.isEmpty()
                    && !explanation.descriptionArabic.isEmpty()
                    && explanation.qualityTier == QuestHelpQualityTier::TierC)
                {
                    explanation.qualityTier = QuestHelpQualityTier::TierB;
                }
            }
        }
    }

    result.qualitySignals.clear();
    result.qualityScore = scoreStructuredExplanation(explanation, &result.qualitySignals);

    explanation.renderedText = buildStructuredText(explanation);
    if (explanation.renderedText.trimmed().isEmpty())
    {
        result.rejectionReason = QStringLiteral("empty_after_sanitize");
        return result;
    }

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("grounding_fields_finalized requestId='%1' title_ar='%2' objective_ar='%3' description_ar='%4' short_explanation_ar='%5' quality_tier='%6' quality_score=%7")
                .arg(request.requestId,
                     explanation.questTitleArabic,
                     explanation.currentObjectiveArabic,
                     explanation.descriptionArabic,
                     explanation.shortExplanationArabic,
                     questHelpQualityTierName(explanation.qualityTier),
                     QString::number(result.qualityScore)));

    result.valid = true;
    result.explanation = explanation;
    return result;
}

QuestExplanationGrounding::ValidationResult QuestExplanationGrounding::buildGroundedFallback(
    const QuestHelpRequest &request,
    const QString &questTitleArabic,
    const QString &currentObjectiveArabic,
    const QString &locationArabic,
    const QString &descriptionArabic)
{
    ValidationResult result;
    StructuredExplanation explanation;

    explanation.questTitleArabic = normalizedCleanArabic(
        questTitleArabic.isEmpty()
            ? fallbackQuestTitleArabic(request.questTitle)
            : resolvedQuestTitleForDisplay(questTitleArabic));
    explanation.currentObjectiveArabic = normalizedCleanArabic(
        currentObjectiveArabic.isEmpty() ? QString() : currentObjectiveArabic);
    explanation.locationArabic = cleanLocationField(
        locationArabic.isEmpty() ? request.locationText : locationArabic);
    explanation.descriptionArabic = cleanDescriptionField(
        descriptionArabic.isEmpty() && looksArabic(request.descriptionText)
            ? request.descriptionText
            : descriptionArabic);
    if (sectionContainsActionableEnglishLeak(explanation.descriptionArabic))
    {
        explanation.descriptionArabic.clear();
    }

    const LocalObjectiveTranslation localObjective =
        buildLocalObjectiveTranslation(request.objectiveText, explanation.locationArabic);
    const auto preferredLocalBrief = [&]() -> QString {
        if (!localObjective.nextStepArabic.isEmpty()
            && !containsLowInformationQuestTemplate(localObjective.nextStepArabic)
            && !sectionsDuplicateMeaningfully(explanation.currentObjectiveArabic, localObjective.nextStepArabic))
        {
            return localObjective.nextStepArabic;
        }
        if (!localObjective.focusArabic.isEmpty() && !containsLowInformationQuestTemplate(localObjective.focusArabic))
        {
            return localObjective.focusArabic;
        }
        return {};
    };
    if (explanation.currentObjectiveArabic.isEmpty() && localObjective.translated)
    {
        explanation.currentObjectiveArabic = localObjective.objectiveArabic;
    }

    if (!explanation.currentObjectiveArabic.isEmpty())
    {
        const QString fallbackBrief = buildFallbackBriefContext(explanation.currentObjectiveArabic,
                                                                explanation.descriptionArabic,
                                                                explanation.locationArabic,
                                                                request.objectiveText);
        explanation.shortExplanationArabic = !fallbackBrief.isEmpty() ? fallbackBrief : preferredLocalBrief();
        explanation.briefContextArabic = explanation.shortExplanationArabic;
        explanation.nextStepArabic.clear();
    }

    explanation.qualityTier = (!explanation.currentObjectiveArabic.isEmpty() && !explanation.descriptionArabic.isEmpty())
        ? (!explanation.shortExplanationArabic.isEmpty() ? QuestHelpQualityTier::TierA
                                                         : QuestHelpQualityTier::TierB)
        : QuestHelpQualityTier::TierC;

    result.qualityScore = scoreStructuredExplanation(explanation, &result.qualitySignals);
    if (result.qualityScore < 68)
    {
        explanation.qualityTier = QuestHelpQualityTier::TierC;
        explanation.shortExplanationArabic.clear();
        explanation.briefContextArabic.clear();
    }
    else if (sectionsDuplicateMeaningfully(explanation.descriptionArabic, explanation.shortExplanationArabic))
    {
        explanation.shortExplanationArabic.clear();
        explanation.briefContextArabic.clear();
    }

    if (explanation.shortExplanationArabic.isEmpty() && !explanation.currentObjectiveArabic.isEmpty())
    {
        const QString recoveredBrief = buildFallbackBriefContext(explanation.currentObjectiveArabic,
                                                                 explanation.descriptionArabic,
                                                                 explanation.locationArabic,
                                                                 request.objectiveText);
        const QString resolvedRecoveredBrief = !recoveredBrief.isEmpty() ? recoveredBrief : preferredLocalBrief();
        if (!resolvedRecoveredBrief.isEmpty()
            && !sectionsDuplicateMeaningfully(explanation.descriptionArabic, resolvedRecoveredBrief))
        {
            explanation.shortExplanationArabic = resolvedRecoveredBrief;
            explanation.briefContextArabic = resolvedRecoveredBrief;
        }
    }

    result.qualitySignals.clear();
    result.qualityScore = scoreStructuredExplanation(explanation, &result.qualitySignals);

    if (sectionContainsActionableEnglishLeak(explanation.descriptionArabic))
    {
        result.rejectionReason = QStringLiteral("description_actionable_english_leak");
        return result;
    }

    explanation.renderedText = buildStructuredText(explanation);
    if (explanation.renderedText.trimmed().isEmpty())
    {
        result.rejectionReason = QStringLiteral("hard_fail_snapshot_too_weak");
        return result;
    }

    result.valid = true;
    result.explanation = explanation;
    return result;
}

