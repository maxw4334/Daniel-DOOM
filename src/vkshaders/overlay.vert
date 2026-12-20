#version 450
// The touch controls: triangles already in clip space, with a colour.
layout(location = 0) in vec2 pos;
layout(location = 1) in vec4 rgba;
layout(location = 0) out vec4 c;
void main()
{
    c = rgba;
    gl_Position = vec4(pos, 0.0, 1.0);
}
