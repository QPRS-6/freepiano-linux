#include "keyboardwidget.h"

#include "core/config.h"
#include "core/keyboard.h"
#include "core/keycodes.h"
#include "core/song.h"
#include "keyboardlayout.h"
#include "lang.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>

#include <algorithm>
#include <cmath>

namespace {

QString doh_name(int note, uint8_t mode, int root) {
  // Number the notes of the selected key: degree 1 is the selected root.
  static const int major_steps[7] = {0, 2, 4, 5, 7, 9, 11};
  static const int minor_steps[7] = {0, 2, 3, 5, 7, 8, 10};
  static const char* degrees[7] = {"1", "2", "3", "4", "5", "6", "7"};
  if (note < 0) note = 0;
  if (note > 127) note = 127;
  int pc = note % 12;
  int root_pc = ((root % 12) + 12) % 12;
  const int* steps = mode == KEY_MODE_MINOR ? minor_steps : major_steps;
  int scale_pc[7];
  for (int i = 0; i < 7; ++i) scale_pc[i] = (root_pc + steps[i]) % 12;
  for (int i = 0; i < 7; ++i) {
    if (scale_pc[i] == pc) return QString::fromLatin1(degrees[i]);
  }
  for (int i = 0; i < 7; ++i) {
    if ((scale_pc[i] + 1) % 12 == pc) return QString("#") + degrees[i];
  }
  for (int i = 0; i < 7; ++i) {
    if ((scale_pc[i] + 11) % 12 == pc) return QString("b") + degrees[i];
  }
  return QString::number(pc + 1);
}

}  // namespace

KeyboardWidget::KeyboardWidget(QWidget* parent) : QWidget(parent) {
  setFocusPolicy(Qt::NoFocus);
  setMinimumSize(480, 120);
  setMouseTracking(true);
  setCursor(Qt::PointingHandCursor);
  rebuild_geometry();
}

QRectF KeyboardWidget::scaled_rect(const Key& key) const {
  return QRectF(ox_ + key.rect.x() * sx_, oy_ + key.rect.y() * sy_,
                key.rect.width() * sx_ - 2.0, key.rect.height() * sy_ - 2.0);
}

QRectF KeyboardWidget::keyRect(uint8_t code) const {
  for (const auto& key : keys_) {
    if (key.code == code) return scaled_rect(key);
  }
  return QRectF();
}

int KeyboardWidget::key_at(const QPointF& position) const {
  for (const auto& key : keys_) {
    if (key.code && scaled_rect(key).contains(position)) return key.code;
  }
  return -1;
}

void KeyboardWidget::press_key(uint8_t code) {
  if (!code) return;
  song_send_event(SM_SYSTEM, SMS_KEY_EVENT, code, 1, true);
  update();
}

void KeyboardWidget::release_key(uint8_t code) {
  if (!code) return;
  song_send_event(SM_SYSTEM, SMS_KEY_EVENT, code, 0, true);
  update();
}

void KeyboardWidget::mousePressEvent(QMouseEvent* event) {
  int code = key_at(event->position());
  if (code < 0) return;

  if (event->button() == Qt::RightButton) {
    emit editKeyRequested((uint8_t)code, event->globalPosition().toPoint());
    event->accept();
    return;
  }

  if (event->button() == Qt::LeftButton) {
    mouse_down_ = true;
    mouse_code_ = code;
    press_key((uint8_t)code);
    event->accept();
  }
}

void KeyboardWidget::mouseMoveEvent(QMouseEvent* event) {
  if (!mouse_down_ || !(event->buttons() & Qt::LeftButton)) return;
  int code = key_at(event->position());
  if (code == mouse_code_) return;

  if (mouse_code_ >= 0) release_key((uint8_t)mouse_code_);
  mouse_code_ = code;
  if (code >= 0) press_key((uint8_t)code);
}

void KeyboardWidget::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || !mouse_down_) return;
  if (mouse_code_ >= 0) release_key((uint8_t)mouse_code_);
  mouse_code_ = -1;
  mouse_down_ = false;
  event->accept();
}

void KeyboardWidget::rebuild_geometry() {
  keys_.clear();
  float x = 0, y = 0;
  const float kw = 32.0f, kh = 29.0f;

  for (const auto& entry : kKeyboardLayout) {
    if (entry.code) {
      keys_.push_back(Key{QRectF(x * kw, y * kh, entry.x * kw, entry.y * kh), entry.code});
      x += entry.x;
    } else {
      if (entry.action & 1) x = entry.x;
      else x += entry.x;
      if (entry.action & 2) y = entry.y;
      else y += entry.y;
    }
  }
}

void KeyboardWidget::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  float max_x = 0, max_y = 0;
  for (const auto& k : keys_) {
    max_x = std::max(max_x, (float)(k.rect.right()));
    max_y = std::max(max_y, (float)(k.rect.bottom()));
  }
  if (max_x <= 0 || max_y <= 0) return;
  double avail_w = std::max(1, width() - 16);
  double avail_h = std::max(1, height() - 12);
  sx_ = sy_ = std::min(avail_w / (max_x + 10), avail_h / (max_y + 8));
  ox_ = (width() - (max_x + 10) * sx_) / 2.0;
  oy_ = (height() - (max_y + 8) * sy_) / 2.0;
}

QString KeyboardWidget::label_for_key(uint8_t code, bool* is_note) const {
  *is_note = false;

  const char* custom = config_bind_get_label(code);
  if (custom && *custom) return QString::fromUtf8(custom);

  key_bind_t bind[8];
  int count = config_bind_get_keydown(code, bind, sizeof(bind) / sizeof(bind[0]));
  if (count > 0) {
    key_bind_t e = bind[0];
    if (e.a == SM_NOTE_ON || e.a == SM_NOTE_OFF) {
      int ch = e.b;
      int note = e.c + config_get_key_octshift((uint8_t)ch) * 12 + config_get_key_transpose((uint8_t)ch);
      int display = config_get_note_display();
      int mode = config_get_key_mode();
      // Relative numbered notation labels the physical key in the base
      // C-major/A-minor scale; fixed numbered notation labels the sounding
      // note in the selected root.
      int root = mode == KEY_MODE_MINOR ? 9 : 0;
      if (display == NOTE_DIAPLAY_FIXED_DOH) {
        note += config_get_key_signature_offset();
        root = config_get_key_root_resolved();
      }
      if (display == NOTE_DISPLAY_NAME) {
        return QString::fromLatin1(config_get_note_name((uint8_t)clamp_value(note, 0, 127)));
      }
      *is_note = true;
      return doh_name(note, mode, root);
    }
    return QString::fromStdString(config_default_keylabel(e));
  }

  count = config_bind_get_keyup(code, bind, sizeof(bind) / sizeof(bind[0]));
  if (count > 0) {
    key_bind_t e = bind[0];
    if (e.a == SM_NOTE_ON || e.a == SM_NOTE_OFF) {
      int note = e.c;
      int display = config_get_note_display();
      int mode = config_get_key_mode();
      int root = mode == KEY_MODE_MINOR ? 9 : 0;
      if (display == NOTE_DIAPLAY_FIXED_DOH) {
        note += config_get_key_signature_offset();
        root = config_get_key_root_resolved();
      }
      if (display == NOTE_DISPLAY_NAME) {
        return QString::fromLatin1(config_get_note_name((uint8_t)clamp_value(note, 0, 127)));
      }
      *is_note = true;
      return doh_name(note, mode, root);
    }
    return QString::fromStdString(config_default_keylabel(e));
  }
  return QString();
}

void KeyboardWidget::paintEvent(QPaintEvent* /*event*/) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  p.setRenderHint(QPainter::TextAntialiasing, true);

  p.fillRect(rect(), QColor(30, 30, 34));

  for (const auto& key : keys_) {
    QRectF r = scaled_rect(key);
    if (r.width() < 2 || r.height() < 2) continue;

    bool pressed = keyboard_get_status(key.code) != 0;
    bool is_note = false;
    QString label = label_for_key(key.code, &is_note);
    bool bound = !label.isEmpty();

    QColor top, bottom, border, text;
    if (pressed) {
      top = QColor(255, 190, 90);
      bottom = QColor(243, 132, 18);
      border = QColor(184, 92, 12);
      text = QColor(64, 32, 0);
    } else if (bound) {
      top = QColor(244, 244, 248);
      bottom = QColor(216, 216, 222);
      border = QColor(112, 112, 120);
      text = QColor(60, 60, 64);
    } else {
      top = QColor(198, 198, 204);
      bottom = QColor(176, 176, 184);
      border = QColor(120, 120, 128);
      text = QColor(96, 96, 100);
    }

    QLinearGradient gradient(r.topLeft(), r.bottomLeft());
    gradient.setColorAt(0, top);
    gradient.setColorAt(1, bottom);
    QPainterPath path;
    path.addRoundedRect(r, 4, 4);
    p.fillPath(path, gradient);
    p.setPen(QPen(border, 1));
    p.drawPath(path);

    if (!label.isEmpty()) {
      QFont f = font();
      int size = (int)std::clamp(r.height() * 0.38, 8.0, 15.0);
      f.setPixelSize(size);
      f.setBold(is_note);
      p.setFont(f);
      p.setPen(text);
      QRectF text_rect = r.adjusted(1, 1, -1, -1);
      QFontMetrics fm(f);
      if (fm.horizontalAdvance(label) > text_rect.width() - 2) {
        f.setPixelSize(std::max(7, size - 2));
        p.setFont(f);
      }
      p.drawText(text_rect, Qt::AlignCenter, label);
    }
  }
}
