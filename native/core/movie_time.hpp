// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
namespace k1 {
// The last audio sample can precede the last picture. Once the queue
// drains its position stops advancing, even before decoder EOF.
inline double movie_time(double time,double played,bool active,double dt,double elapsed){
    if(played>=0&&active)return std::max(time,played);
    return std::max(played,time+std::clamp(std::max(dt,elapsed),0.,1.));
}
}
