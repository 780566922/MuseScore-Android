/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2021 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "templatepaintview.h"

#include "stringutils.h"

#include "notation/imasternotation.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measurebase.h"
#include "engraving/dom/score.h"
#include "engraving/dom/text.h"
#include "translation.h"

#include "log.h"

using namespace mu::project;
using namespace mu::notation;
using namespace muse;
using namespace muse::actions;

TemplatePaintView::TemplatePaintView(QQuickItem* parent)
    : AbstractNotationPaintView(parent)
{
    setReadonly(true);
}

TemplatePaintView::~TemplatePaintView()
{
    resetNotation();
}

void TemplatePaintView::load(const QString& templatePath)
{
    if (templatePath.isEmpty()) {
        return;
    }

    if (m_templatePath == templatePath) {
        return;
    }

    m_notationProject = notationCreator()->newProject(iocContext());

    m_templatePath = templatePath;

    AbstractNotationPaintView::load();
}

QString TemplatePaintView::zoomInSequence() const
{
    return shortcutsTitleByActionCode("zoomin");
}

QString TemplatePaintView::zoomOutSequence() const
{
    return shortcutsTitleByActionCode("zoomout");
}

void TemplatePaintView::adjustCanvas()
{
    qreal scaling = resolveDefaultScaling();

    if (qFuzzyIsNull(scaling) || scaling < 0) {
        return;
    }

    setScaling(scaling, PointF());
    moveCanvasToCenter();
}

qreal TemplatePaintView::resolveDefaultScaling() const
{
    //! NOTE: this value was found experimentally
    constexpr qreal PROPORTION_FACTOR = 1.2;

    RectF notationRect = notationContentRect();

    qreal widthScaling = width() / notationRect.width() / PROPORTION_FACTOR;
    qreal heightScaling = height() / notationRect.height() / PROPORTION_FACTOR;

    return std::min(widthScaling, heightScaling);
}

void TemplatePaintView::onViewSizeChanged()
{
    adjustCanvas();
}

void TemplatePaintView::onNotationSetup()
{
    resetNotation();

    m_notationProject = notationCreator()->newProject(iocContext());

    Ret ret = m_notationProject->load(m_templatePath);

    if (!ret) {
        LOGE() << ret.toString();
        return;
    }

    // The built-in template score carries its English title in a title frame.
    // Show the localized template name in the live preview so the preview does
    // not stay English when the UI language is Chinese (or any other).
    if (m_notationProject && m_notationProject->masterNotation()) {
        if (mu::engraving::Score* score = m_notationProject->masterNotation()->masterScore()) {
            if (mu::engraving::MeasureBase* mb = score->first(); mb && mb->isVBox()) {
                for (mu::engraving::EngravingItem* e : mb->el()) {
                    if (!e->isText()) {
                        continue;
                    }
                    mu::engraving::Text* t = mu::engraving::toText(e);
                    const QString text = t->plainText().toQString();
                    const QString translated = muse::qtrc("project/template", text.toUtf8().data());
                    if (!translated.isEmpty() && translated != text) {
                        t->setPlainText(translated);
                        t->triggerLayout();
                    }
                }
            }
            score->doLayout();
        }
    }

    setNotation(m_notationProject->masterNotation()->notation());

    if (m_notationProject) {
        adjustCanvas();
    }
}

void TemplatePaintView::resetNotation()
{
    setNotation(nullptr);

    m_notationProject = nullptr;
}

QString TemplatePaintView::shortcutsTitleByActionCode(const ActionCode& code) const
{
    muse::shortcuts::Shortcut shortcut = shortcutsRegister()->shortcut(code);
    return muse::shortcuts::sequencesToNativeText(shortcut.sequences);
}
