#include "TextBoxPeer.hpp"
#include <algorithm>

namespace composia::text_automation {
namespace {
// Ordinary text can have several RichEdit runs due to script and font fallback.
static bool paragraph_attribute(TEXTATTRIBUTEID id) {
    return id == UIA_BulletStyleAttributeId || id == UIA_TabsAttributeId ||
           (id >= UIA_HorizontalTextAlignmentAttributeId && id <= UIA_IndentationTrailingAttributeId);
}

wil::unique_variant attribute(ITextRange2& run, TEXTATTRIBUTEID id, const TextBox::Options& options) {
    wil::unique_variant v;
    auto integer = [&](long n) {
        v.vt = VT_I4;
        v.lVal = n;
    };
    auto number = [&](double n) {
        v.vt = VT_R8;
        v.dblVal = n;
    };
    auto boolean = [&](bool b) {
        v.vt = VT_BOOL;
        v.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
    };
    auto get = [](auto* obj, auto method) {
        long n{};
        THROW_IF_FAILED((obj->*method)(&n));
        return n;
    };
    if (id == UIA_IsReadOnlyAttributeId) {
        boolean(options.readOnly);
    } else if (paragraph_attribute(id)) {
        wil::com_ptr<ITextPara> p;
        THROW_IF_FAILED(run.GetPara(p.put()));
        float x{};
        switch (id) {
        case UIA_BulletStyleAttributeId:
            integer((get(p.get(), &ITextPara::GetListType) & 0xffff) == tomListBullet ? BulletStyle_FilledRoundBullet
                                                                                      : BulletStyle_None);
            break;
        case UIA_HorizontalTextAlignmentAttributeId:
            integer(get(p.get(), &ITextPara::GetAlignment));
            break;
        case UIA_IndentationFirstLineAttributeId:
            THROW_IF_FAILED(p->GetFirstLineIndent(&x));
            number(x);
            break;
        case UIA_IndentationLeadingAttributeId:
            THROW_IF_FAILED(p->GetLeftIndent(&x));
            number(x);
            break;
        case UIA_IndentationTrailingAttributeId:
            THROW_IF_FAILED(p->GetRightIndent(&x));
            number(x);
            break;
        case UIA_TabsAttributeId: {
            const auto count = get(p.get(), &ITextPara::GetTabCount);
            THROW_HR_IF(E_UNEXPECTED, count < 0);
            Array tabs{SafeArrayCreateVector(VT_R8, 0, count)};
            THROW_IF_NULL_ALLOC(tabs.get());
            for (long i = 0; i < count; ++i) {
                long align{}, leader{};
                THROW_IF_FAILED(p->GetTab(i, &x, &align, &leader));
                double pos = x;
                THROW_IF_FAILED(SafeArrayPutElement(tabs.get(), &i, &pos));
            }
            v.vt = VT_ARRAY | VT_R8;
            v.parray = tabs.release();
            break;
        }
        }
    } else {
        wil::com_ptr<ITextFont2> f;
        THROW_IF_FAILED(run.GetFont2(f.put()));
        auto font = [&](auto method) { return get(f.get(), method); };
        switch (id) {
        case UIA_AnimationStyleAttributeId:
            integer(font(&ITextFont::GetAnimation));
            break;
        case UIA_BackgroundColorAttributeId: {
            const auto color = font(&ITextFont::GetBackColor);
            integer(color == tomAutoColor ? options.background : color);
            break;
        }
        case UIA_CapStyleAttributeId:
            integer(font(&ITextFont::GetAllCaps)     ? CapStyle_AllCap
                    : font(&ITextFont::GetSmallCaps) ? CapStyle_SmallCap
                                                     : CapStyle_None);
            break;
        case UIA_CultureAttributeId:
            integer(font(&ITextFont::GetLanguageID));
            break;
        case UIA_FontNameAttributeId:
            v.vt = VT_BSTR;
            THROW_IF_FAILED(f->GetName(&v.bstrVal));
            break;
        case UIA_FontSizeAttributeId: {
            float points{};
            THROW_IF_FAILED(f->GetSize(&points));
            number(points);
            break;
        }
        case UIA_FontWeightAttributeId:
            integer(font(&ITextFont::GetWeight));
            break;
        case UIA_ForegroundColorAttributeId: {
            const auto color = font(&ITextFont::GetForeColor);
            integer(color == tomAutoColor ? options.foreground : color);
            break;
        }
        case UIA_IsHiddenAttributeId:
            boolean(font(&ITextFont::GetHidden));
            break;
        case UIA_IsItalicAttributeId:
            boolean(font(&ITextFont::GetItalic));
            break;
        case UIA_IsSubscriptAttributeId:
            boolean(font(&ITextFont::GetSubscript));
            break;
        case UIA_IsSuperscriptAttributeId:
            boolean(font(&ITextFont::GetSuperscript));
            break;
        case UIA_OutlineStylesAttributeId: {
            long effects{}, mask{};
            THROW_IF_FAILED(f->GetEffects(&effects, &mask));
            integer(((effects & CFE_OUTLINE) ? OutlineStyles_Outline : 0) |
                    ((effects & CFE_SHADOW) ? OutlineStyles_Shadow : 0) |
                    ((effects & CFE_IMPRINT) ? OutlineStyles_Engraved : 0) |
                    ((effects & CFE_EMBOSS) ? OutlineStyles_Embossed : 0));
            break;
        }
        case UIA_StrikethroughStyleAttributeId:
            integer(font(&ITextFont2::GetDoubleStrike)   ? TextDecorationLineStyle_Double
                    : font(&ITextFont::GetStrikeThrough) ? TextDecorationLineStyle_Single
                                                         : TextDecorationLineStyle_None);
            break;
        case UIA_TextFlowDirectionsAttributeId: {
            const auto script = font(&ITextFont2::GetCharRep);
            bool rtl = script == tomHebrew || script == tomArabic || script == tomSyriac || script == tomThaana ||
                       script == tomNKo;
            // Numeric runs can inherit the surrounding Arabic or Hebrew font.
            if (rtl) {
                const long cp = get(&run, &ITextRange::GetChar);
                const auto ch = static_cast<wchar_t>(cp);
                WORD type{};
                if (cp >= 0 && cp <= 0xffff && GetStringTypeW(CT_CTYPE2, &ch, 1, &type) &&
                    (type == C2_EUROPENUMBER || type == C2_ARABICNUMBER)) {
                    rtl = false;
                }
            }
            integer(rtl ? FlowDirections_RightToLeft : FlowDirections_Default);
            break;
        }
        case UIA_UnderlineStyleAttributeId:
            integer(font(&ITextFont::GetUnderline) & 0xff);
            break;
        }
    }
    return v;
}

static bool same_attribute(const VARIANT& a, const VARIANT& b) {
    if (a.vt != b.vt) { return false; }
    switch (a.vt) {
    case VT_BOOL:
        return a.boolVal == b.boolVal;
    case VT_I4:
        return a.lVal == b.lVal;
    case VT_R8:
        return a.dblVal == b.dblVal;
    case VT_BSTR:
        return a.bstrVal && b.bstrVal &&
               CompareStringOrdinal(a.bstrVal, SysStringLen(a.bstrVal), b.bstrVal, SysStringLen(b.bstrVal), TRUE) ==
                   CSTR_EQUAL;
    case VT_ARRAY | VT_R8: {
        auto* x = a.parray;
        auto* y = b.parray;
        if (!x || !y || x->cDims != 1 || y->cDims != 1 || x->rgsabound[0].cElements != y->rgsabound[0].cElements) {
            return false;
        }
        long i = x->rgsabound[0].lLbound, j = y->rgsabound[0].lLbound;
        for (ULONG n = 0; n < x->rgsabound[0].cElements; ++n, ++i, ++j) {
            double left{}, right{};
            THROW_IF_FAILED(SafeArrayGetElement(x, &i, &left));
            THROW_IF_FAILED(SafeArrayGetElement(y, &j, &right));
            if (left != right) { return false; }
        }
        return true;
    }
    }
    return false;
}

}

template <class Visit> void Attributes::each(TEXTATTRIBUTEID id, bool back, Visit visit) {

    const long first = position(*run, startEdge), last = position(*run, endEdge);
    if (first == last || id == UIA_IsReadOnlyAttributeId) {
        visit(first, last, attribute(*run, id, options));
        return;
    }
    const auto kind = paragraph_attribute(id) ? tomParaFormat : tomCharFormat;
    for (long at = back ? last : first; back ? at > first : at < last;) {
        THROW_IF_FAILED(run->SetRange(at, at));
        long moved{};
        THROW_IF_FAILED(back ? run->MoveStart(kind, -1, &moved) : run->MoveEnd(kind, 1, &moved));
        const long lo = back ? std::max(first, position(*run, startEdge)) : at;
        const long hi = back ? at : std::min(last, position(*run, endEdge));
        THROW_HR_IF(E_UNEXPECTED, hi <= lo);
        THROW_IF_FAILED(run->SetRange(lo, hi));
        if (!visit(lo, hi, attribute(*run, id, options))) { break; }
        at = back ? lo : hi;
    }
}

HRESULT Attributes::value(TEXTATTRIBUTEID id, VARIANT* out) {
    wil::unique_variant value;
    bool mixed = false;
    each(id, false, [&](long, long, wil::unique_variant current) {
        if (current.vt == VT_EMPTY) { return false; }
        if (value.vt == VT_EMPTY) {
            value = std::move(current);
        } else {
            mixed = !same_attribute(value, current);
        }
        return !mixed;
    });
    if (mixed || value.vt == VT_EMPTY) {
        out->vt = VT_UNKNOWN;
        return mixed ? UiaGetReservedMixedAttributeValue(&out->punkVal) : UiaGetReservedNotSupportedValue(&out->punkVal);
    }
    *out = value.release();
    return S_OK;
}

bool Attributes::find(TEXTATTRIBUTEID id, const VARIANT& val, bool back) {
    long first = -1, last = -1;
    bool supported = true;
    each(id, back, [&](long lo, long hi, const VARIANT& current) {
        if (current.vt == VT_EMPTY) {
            supported = false;
            return false;
        }
        if (!same_attribute(current, val)) { return first < 0; }
        if (first < 0 || back) { first = lo; }
        if (last < 0 || !back) { last = hi; }
        return true;
    });
    THROW_HR_IF(static_cast<HRESULT>(UIA_E_NOTSUPPORTED), !supported);
    if (first < 0) { return false; }
    THROW_IF_FAILED(run->SetRange(first, last));
    return true;
}
}
