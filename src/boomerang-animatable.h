/* Copyright 2026 Mat Booth
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef BOOMERANG_ANIMATABLE_H_
#define BOOMERANG_ANIMATABLE_H_

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define BOOMERANG_TYPE_ANIMATABLE (boomerang_animatable_get_type ())

G_DECLARE_FINAL_TYPE (BoomerangAnimatable, boomerang_animatable, BOOMERANG, ANIMATABLE, GObject)

void boomerang_animatable_start (BoomerangAnimatable *anim, float target);

float boomerang_animatable_get_value (BoomerangAnimatable *anim);

float boomerang_animatable_get_start (BoomerangAnimatable *anim);

float boomerang_animatable_get_target (BoomerangAnimatable *anim);

BoomerangAnimatable *boomerang_animatable_new (GtkWidget *widget, float start, float min, float max);

G_END_DECLS

#endif /* BOOMERANG_ANIMATABLE_H_ */
