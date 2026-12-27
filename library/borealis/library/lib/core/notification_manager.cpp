/*
Borealis, a Nintendo Switch UI Library
Copyright (C) 2019  natinusala
Copyright (C) 2024  xfangfang

This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
        the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#include <algorithm>
#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/notification_manager.hpp>
#include <cmath>

namespace brls
{

NotificationManager::NotificationManager()
{
    float width = Application::getStyle().getMetric("brls/notification/width");
    this->setWidth(width);
    this->setTranslationX(Application::ORIGINAL_WINDOW_WIDTH - width);
    this->setAxis(Axis::COLUMN);
    this->setAlignItems(AlignItems::FLEX_END); // each as wide as its text, at the right edge
}

void NotificationManager::notify(const std::string& text)
{
    // Create the notification
    brls::Logger::debug("Showing notification \"{}\"", text);

    // The app may change the width after this manager was made (TWNS sets it once
    // its theme is loaded).
    float width = Application::getStyle().getMetric("brls/notification/width");
    this->setWidth(width);
    this->setTranslationX(Application::ORIGINAL_WINDOW_WIDTH - width);

    auto* notification = new Notification(text);
    this->addView(notification, 0);

    // Timeout timer
    auto style    = Application::getStyle();
    float timeout = style.getMetric("brls/animations/notification_timeout");
    float show    = style.getMetric("brls/animations/notification_show");
    float slide   = style.getMetric("brls/notification/slide");
    notification->timeoutTimer.reset(slide);
    notification->timeoutTimer.addStep(0.0f, (int)show, EasingFunction::quadraticOut);
    notification->timeoutTimer.addStep(0.0f, (int)timeout, EasingFunction::linear);
    notification->timeoutTimer.addStep(slide, (int)show, EasingFunction::quadraticOut);

    notification->timeoutTimer.setTickCallback([notification, slide]()
        {
            float position = notification->timeoutTimer.getValue();
            notification->setTranslationX(position);
            notification->setAlpha(1.0f - position / slide);
        });

    notification->timeoutTimer.setEndCallback([this, notification](bool finished)
        { this->removeView(notification); });

    notification->timeoutTimer.start();
}

NotificationManager::~NotificationManager()
{
    std::vector<View*> views = this->getChildren();
    for (auto& view : views)
    {
        auto label = dynamic_cast<Notification*>(view);
        label->timeoutTimer.stop();
    }
}

Notification::Notification(const std::string& text)
{
    this->setBackground(ViewBackground::BACKDROP);
    auto style    = Application::getStyle();
    float padding = style.getMetric("brls/notification/padding");
    this->setPadding(padding);
    this->label = new Label();
    this->label->setText(text);
    // TWNS: as wide as the text, up to the widest a notification may be.
    NVGcontext* vg = Application::getNVGContext();
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgFontSize(vg, this->label->getFontSize());
    constexpr float ROOM = 2; // a text exactly as wide as its label may wrap
    const float needed   = nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, nullptr) + ROOM + padding * 2;
    this->setWidth(std::min(std::ceil(needed), style.getMetric("brls/notification/width")));
    this->label->setTextColor(RGB(255, 255, 255));
    this->addView(label);
}

Notification::~Notification() = default;

}; // namespace brls
