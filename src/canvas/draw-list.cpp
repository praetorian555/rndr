#include "rndr/canvas/draw-list.hpp"

// Recording is the same on both backends. Executing, blits and timestamps are OpenGL's here, and the web's in
// web/draw-list.cpp.
#if !RNDR_WEB
#include "glad/glad.h"
#endif

#include "rndr/canvas/brush.hpp"
#include "rndr/canvas/context.hpp"
#include "rndr/canvas/mesh.hpp"
#include "rndr/canvas/render-target.hpp"
#include "rndr/canvas/timestamp-query.hpp"
#include "rndr/trace.hpp"
#include "rndr/log.hpp"

void Rndr::Canvas::DrawList::SetViewport(i32 x, i32 y, i32 width, i32 height)
{
    Impl::SetViewportCommand cmd;
    cmd.x = x;
    cmd.y = y;
    cmd.width = width;
    cmd.height = height;
    RNDR_LOG_IF_FAILED(m_commands.EmplaceBack(cmd));
}

void Rndr::Canvas::DrawList::SetRenderTarget(const RenderTarget& target)
{
    Impl::SetRenderTargetCommand cmd;
    cmd.target = &target;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
    m_target_color_format = target.GetColorAttachmentCount() > 0 ? target.GetColorAttachment(0).GetDesc().format : Format::EnumCount;
}

void Rndr::Canvas::DrawList::SetRenderTarget(const Context& context)
{
    Impl::SetContextCommand cmd;
    cmd.context = &context;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
    m_target_color_format = context.GetColorFormat();
}

void Rndr::Canvas::DrawList::Clear(const Vector4f& color, f32 depth, i32 stencil)
{
    Impl::ClearCommand cmd;
    cmd.color = color;
    cmd.depth = depth;
    cmd.stencil = stencil;
    cmd.clear_color = true;
    cmd.clear_depth = true;
    cmd.clear_stencil = true;
    RNDR_LOG_IF_FAILED(m_commands.EmplaceBack(cmd));
}

void Rndr::Canvas::DrawList::ClearColor(const Vector4f& color)
{
    Impl::ClearCommand cmd;
    cmd.color = color;
    cmd.clear_color = true;
    cmd.clear_depth = false;
    cmd.clear_stencil = false;
    RNDR_LOG_IF_FAILED(m_commands.EmplaceBack(cmd));
}

void Rndr::Canvas::DrawList::ClearDepthStencil(f32 depth, i32 stencil)
{
    Impl::ClearCommand cmd;
    cmd.depth = depth;
    cmd.stencil = stencil;
    cmd.clear_color = false;
    cmd.clear_depth = true;
    cmd.clear_stencil = true;
    RNDR_LOG_IF_FAILED(m_commands.EmplaceBack(cmd));
}

void Rndr::Canvas::DrawList::Draw(Mesh& mesh, Brush& brush)
{
    Impl::DrawMeshCommand cmd;
    cmd.mesh = &mesh;
    cmd.brush = &brush;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

void Rndr::Canvas::DrawList::DrawInstanced(Mesh& mesh, Brush& brush, u32 instance_count)
{
    Impl::DrawMeshInstancedCommand cmd;
    cmd.mesh = &mesh;
    cmd.brush = &brush;
    cmd.instance_count = instance_count;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

// void Rndr::Canvas::DrawList::DrawIndirect(const Mesh& mesh, Brush& brush, const DrawCommandBuffer<DrawCommand>& commands)
// {
//     Impl::DrawIndirectCommand cmd;
//     cmd.mesh = &mesh;
//     cmd.brush = &brush;
//     cmd.commands = &commands;
//     m_commands.EmplaceBack(cmd);
// }
//
// void Rndr::Canvas::DrawList::DrawIndexedIndirect(const Mesh& mesh, Brush& brush, const DrawCommandBuffer<DrawIndexedCommand>& commands)
// {
//     Impl::DrawIndexedIndirectCommand cmd;
//     cmd.mesh = &mesh;
//     cmd.brush = &brush;
//     cmd.commands = &commands;
//     m_commands.EmplaceBack(cmd);
// }

void Rndr::Canvas::DrawList::Dispatch(Brush& brush, u32 group_count_x, u32 group_count_y, u32 group_count_z)
{
    Impl::DispatchCommand cmd;
    cmd.brush = &brush;
    cmd.group_count_x = group_count_x;
    cmd.group_count_y = group_count_y;
    cmd.group_count_z = group_count_z;
    RNDR_LOG_IF_FAILED(m_commands.EmplaceBack(cmd));
}

#if !RNDR_WEB
void Rndr::Canvas::DrawList::Blit(const Texture& source, const RenderTarget& destination, TextureFilter filter)
{
    BlitTexture(source, 0, 0, source.GetDesc().width, source.GetDesc().height, destination.GetNativeHandle(), 0, 0,
                destination.GetWidth(), destination.GetHeight(), filter);
}

void Rndr::Canvas::DrawList::Blit(const Texture& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height,
                                  const RenderTarget& destination, i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height,
                                  TextureFilter filter)
{
    BlitTexture(source, src_x, src_y, src_width, src_height, destination.GetNativeHandle(), dst_x, dst_y, dst_width, dst_height,
                filter);
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, const RenderTarget& destination, TextureFilter filter)
{
    BlitTarget(source, 0, 0, source.GetWidth(), source.GetHeight(), destination.GetNativeHandle(), 0, 0, destination.GetWidth(),
               destination.GetHeight(), filter);
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height,
                                  const RenderTarget& destination, i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height,
                                  TextureFilter filter)
{
    BlitTarget(source, src_x, src_y, src_width, src_height, destination.GetNativeHandle(), dst_x, dst_y, dst_width, dst_height,
               filter);
}

void Rndr::Canvas::DrawList::Blit(const Texture& source, const Context& destination, TextureFilter filter)
{
    BlitTexture(source, 0, 0, source.GetDesc().width, source.GetDesc().height, 0, 0, 0, destination.GetWidth(),
                destination.GetHeight(), filter);
}

void Rndr::Canvas::DrawList::Blit(const Texture& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height,
                                  const Context& destination, i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height,
                                  TextureFilter filter)
{
    (void)destination;
    BlitTexture(source, src_x, src_y, src_width, src_height, 0, dst_x, dst_y, dst_width, dst_height, filter);
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, const Context& destination, TextureFilter filter)
{
    BlitTarget(source, 0, 0, source.GetWidth(), source.GetHeight(), 0, 0, 0, destination.GetWidth(), destination.GetHeight(),
               filter);
}

void Rndr::Canvas::DrawList::Blit(const RenderTarget& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height,
                                  const Context& destination, i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height,
                                  TextureFilter filter)
{
    (void)destination;
    BlitTarget(source, src_x, src_y, src_width, src_height, 0, dst_x, dst_y, dst_width, dst_height, filter);
}

void Rndr::Canvas::DrawList::BlitTexture(const Texture& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height,
                                         u32 destination_handle, i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height,
                                         TextureFilter filter)
{
    Impl::BlitCommand cmd;
    cmd.source = &source;
    cmd.destination_handle = destination_handle;
    cmd.src_x = src_x;
    cmd.src_y = src_y;
    cmd.src_width = src_width;
    cmd.src_height = src_height;
    cmd.dst_x = dst_x;
    cmd.dst_y = dst_y;
    cmd.dst_width = dst_width;
    cmd.dst_height = dst_height;
    cmd.filter = filter;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

void Rndr::Canvas::DrawList::BlitTarget(const RenderTarget& source, i32 src_x, i32 src_y, i32 src_width, i32 src_height,
                                        u32 destination_handle, i32 dst_x, i32 dst_y, i32 dst_width, i32 dst_height,
                                        TextureFilter filter)
{
    Impl::BlitTargetCommand cmd;
    cmd.source = &source;
    cmd.destination_handle = destination_handle;
    cmd.src_x = src_x;
    cmd.src_y = src_y;
    cmd.src_width = src_width;
    cmd.src_height = src_height;
    cmd.dst_x = dst_x;
    cmd.dst_y = dst_y;
    cmd.dst_width = dst_width;
    cmd.dst_height = dst_height;
    cmd.filter = filter;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}

void Rndr::Canvas::DrawList::WriteTimestamp(TimestampQuery& query)
{
    Impl::WriteTimestampCommand cmd;
    cmd.query = &query;
    RNDR_LOG_IF_FAILED(m_commands.PushBack(std::move(cmd)));
}
#endif

void Rndr::Canvas::DrawList::BeginEvent(const char* event_name)
{
    RNDR_LOG_IF_FAILED(m_commands.EmplaceBack<Impl::BeginEventCommand>({event_name}));
}

void Rndr::Canvas::DrawList::EndEvent(const char* event_name)
{
    RNDR_LOG_IF_FAILED(m_commands.EmplaceBack<Impl::EndEventCommand>({event_name}));
}

#if !RNDR_WEB
void Rndr::Canvas::DrawList::Execute()
{
    RNDR_CPU_EVENT_SCOPED("Canvas::DrawList::Execute");

    for (u64 i = 0; i < m_commands.GetSize(); ++i)
    {
        m_commands[i]->Visit(Opal::Overloaded{
            [](const Impl::SetViewportCommand& c) { glViewport(c.x, c.y, c.width, c.height); },
            [](const Impl::SetRenderTargetCommand& c) { glBindFramebuffer(GL_FRAMEBUFFER, c.target->GetNativeHandle()); },
            [](const Impl::SetContextCommand& c)
            {
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glViewport(0, 0, c.context->GetWidth(), c.context->GetHeight());
            },
            [](const Impl::DrawMeshCommand& c)
            {
                (void)c.brush->Apply();
                c.mesh->Upload();
                glBindVertexArray(c.mesh->GetNativeHandle());
                if (c.mesh->HasIndices())
                {
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(c.mesh->GetIndexCount()), GL_UNSIGNED_INT, nullptr);
                }
                else
                {
                    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(c.mesh->GetVertexCount()));
                }
            },
            [](const Impl::DrawMeshInstancedCommand& c)
            {
                (void)c.brush->Apply();
                c.mesh->Upload();
                glBindVertexArray(c.mesh->GetNativeHandle());
                if (c.mesh->HasIndices())
                {
                    glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(c.mesh->GetIndexCount()), GL_UNSIGNED_INT,
                                            nullptr, static_cast<GLsizei>(c.instance_count));
                }
                else
                {
                    glDrawArraysInstanced(GL_TRIANGLES, 0, static_cast<GLsizei>(c.mesh->GetVertexCount()),
                                          static_cast<GLsizei>(c.instance_count));
                }
            },
            [](const Impl::DispatchCommand& c)
            {
                (void)c.brush->Apply();
                glDispatchCompute(c.group_count_x, c.group_count_y, c.group_count_z);
                glMemoryBarrier(GL_ALL_BARRIER_BITS);
            },
            [](const Impl::ClearCommand& c)
            {
                GLbitfield mask = 0;
                if (c.clear_color)
                {
                    glClearColor(c.color.x, c.color.y, c.color.z, c.color.w);
                    mask |= GL_COLOR_BUFFER_BIT;
                }
                if (c.clear_depth)
                {
                    glClearDepth(static_cast<GLdouble>(c.depth));
                    mask |= GL_DEPTH_BUFFER_BIT;
                }
                if (c.clear_stencil)
                {
                    glClearStencil(c.stencil);
                    mask |= GL_STENCIL_BUFFER_BIT;
                }
                if (mask != 0)
                {
                    // A brush from a previous frame may have left depth writes disabled or the
                    // scissor test enabled. Both silently corrupt the clear (depth would not be
                    // written, and the clear would be confined to the scissor rectangle), so reset
                    // them to the state glClear expects. Brushes reenable them as needed on Apply.
                    glDepthMask(GL_TRUE);
                    glDisable(GL_SCISSOR_TEST);
                    glClear(mask);
                }
            },
            [](const Impl::BlitCommand& c)
            {
                // A texture is not directly blittable, so attach it to a throwaway read framebuffer
                // and blit from there into the destination's draw buffer (color attachment 0).
                GLuint read_fbo = 0;
                glCreateFramebuffers(1, &read_fbo);
                glNamedFramebufferTexture(read_fbo, GL_COLOR_ATTACHMENT0, c.source->GetNativeHandle(), 0);
                glNamedFramebufferReadBuffer(read_fbo, GL_COLOR_ATTACHMENT0);

                const GLenum filter = c.filter == TextureFilter::Nearest ? GL_NEAREST : GL_LINEAR;

                glBlitNamedFramebuffer(read_fbo, c.destination_handle, c.src_x, c.src_y, c.src_x + c.src_width,
                                       c.src_y + c.src_height, c.dst_x, c.dst_y, c.dst_x + c.dst_width, c.dst_y + c.dst_height,
                                       GL_COLOR_BUFFER_BIT, filter);

                glDeleteFramebuffers(1, &read_fbo);
            },
            [](const Impl::BlitTargetCommand& c)
            {
                // Both endpoints are framebuffers, so blit directly between them. Reads come from the
                // source's color attachment 0 and land in the destination's draw buffer.
                glNamedFramebufferReadBuffer(c.source->GetNativeHandle(), GL_COLOR_ATTACHMENT0);

                const GLenum filter = c.filter == TextureFilter::Nearest ? GL_NEAREST : GL_LINEAR;

                glBlitNamedFramebuffer(c.source->GetNativeHandle(), c.destination_handle, c.src_x, c.src_y, c.src_x + c.src_width,
                                       c.src_y + c.src_height, c.dst_x, c.dst_y, c.dst_x + c.dst_width, c.dst_y + c.dst_height,
                                       GL_COLOR_BUFFER_BIT, filter);
            },
            [](const Impl::WriteTimestampCommand& c)
            {
                (void)c.query->Record();
            },
            [](const Impl::BeginEventCommand& c)
            {
                Trace::BeginGpuEvent(c.event_name);
            },
            [](const Impl::EndEventCommand& c)
            {
                Trace::EndGpuEvent(c.event_name);
            }
        });
    }

    m_commands.Clear();
}
#endif
