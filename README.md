# AndroPC

تطبيق Android لتشغيل ألعاب Windows. كود التطبيق مكتوب من الصفر.

## الحالة: 0.1.0

يعمل الآن:

- فحص الهاتف: المعالج، الذاكرة، حجم صفحات النظام، وبطاقة الرسوميات عبر Vulkan.
- إضافة لعبة من مجلد، مع اختيار ملف التشغيل تلقائياً وإمكانية تغييره.
- قراءة ملف اللعبة لمعرفة نوعه (32 أو 64 بت) ونسخة DirectX والحماية ضد الغش.
- اختيار طبقة الرسوميات المناسبة للعبة وللهاتف.
- العربية والإنجليزية.
- محرك Box64 داخل التطبيق: يشغّل برنامج x86_64 صغيراً، من زر «اختبار المحرك» في صفحة «هذا الهاتف».
- Wine مع دعم 32 بت داخل التطبيق، ويُفك عند أول ضغطة على «اختبار Windows».

لا يعمل بعد: **تشغيل الألعاب**. الهدف الأول GTA IV (32 بت، DirectX 9). ينقص نجاح «اختبار Windows» على هاتف حقيقي، ثم الشاشة والرسوميات والصوت والإدخال.

Box64 نجح على محاكي Android يترجم ARM64. وعلى المحاكي نفسه يبدأ Wine ثم يقف قبل إنشاء مجلد Windows، ولم تُعرف نتيجته بعد على هاتف حقيقي.

## بنية الكود

| المجلد | الوظيفة |
|---|---|
| `app/src/main/cpp` | فحص Vulkan ‏(C++) |
| `engine` (في جذر المشروع) | تجهيز Box64 وWine، ومشغّل Wine ‏(`winestart.c`)، وبرنامجا الاختبار |
| `engine` | تشغيل برامج الحاسوب عبر Box64، وبرامج Windows عبر Wine |
| `device` | تقرير الهاتف والحكم عليه |
| `pe` | قراءة ملفات EXE وDLL |
| `library` | فحص مجلدات الألعاب وحفظ المكتبة |
| `plan` | اختيار المكوّنات لكل لعبة |
| `ui` | الشاشات |

المجلدات الستة الأخيرة داخل `app/src/main/java/com/andropc/app`.

## المكوّنات الخارجية

موجود:

- Box64 ‏0.4.5 لترجمة المعالج (MIT).
- Wine ‏11.16 من [Hangover](https://github.com/AndreRH/hangover) ‏(LGPL)، من حزم [Termux](https://github.com/termux/termux-packages)، ومعه `wowbox64` لترجمة برامج 32 بت، وFreeType وlibpng وzlib وbzip2 وbrotli. النسخ وبصماتها في `engine/wine.py`. نغيّر فيها المسارات الثابتة فقط.

مخطط له: DXVK وVKD3D-Proton للرسوميات. لكل منها ترخيصه، ويجب نشر أي تعديل نجريه على Wine أو VKD3D-Proton ‏(LGPL).

لا يُنسخ أي كود من Winlator أو GameNative أو DroidDeck أو Bannerlator أو BannerHub.

## البناء

المحرك أولاً، من Git Bash (مرة واحدة، أو بعد تغيير شيء في `engine`):

```bash
bash engine/build.sh
python -I engine/wine.py
engine/wintest/build.bat
```

ثم التطبيق:

```powershell
.\gradlew.bat :app:testDebugUnitTest :app:assembleDebug
```

الملف الناتج: `app/build/outputs/apk/debug/app-debug.apk`
