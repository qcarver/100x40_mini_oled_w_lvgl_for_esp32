/*
 * SPDX-FileCopyrightText: 2021-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include "lvgl.h"
#include <math.h>
#include <stdlib.h>

#define BASE_CUBE_SIZE 15
#define MIN_CUBE_SIZE 5
#define CENTER_X 50
#define CENTER_Y 20
#define FRAME_COUNT 32
#define ANIMATION_DURATION 2000  // 2 seconds (twice as slow)
#define PERSPECTIVE_DISTANCE 300  // 20x cube volume for perspective

// Cube vertices in 3D space
static const float cube_vertices[8][3] = {
    {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},  // back face
    {-1, -1, 1},  {1, -1, 1},  {1, 1, 1},  {-1, 1, 1}    // front face
};

// Cube edges (vertex index pairs)
static const int cube_edges[12][2] = {
    {0, 1}, {1, 2}, {2, 3}, {3, 0},  // back face
    {4, 5}, {5, 6}, {6, 7}, {7, 4},  // front face
    {0, 4}, {1, 5}, {2, 6}, {3, 7}   // connecting edges
};

static lv_obj_t *canvas;
static lv_color_t *canvas_buf;
static lv_timer_t *animation_timer;
static int current_frame = 0;

// Animation state variables
static float z_position = 0.0f;
static float x_offset = 0.0f;
static float z_direction = 1.0f;
static float x_direction = 1.0f;
static int direction_change_counter = 0;

// Simple pseudo-random number generator for movement
static int simple_rand(void)
{
    static int seed = 12345;
    seed = (seed * 1103515245 + 12345) & 0x7fffffff;
    return seed;
}

// Project 3D point to 2D screen coordinates with perspective
static void project_point(float x, float y, float z, int *screen_x, int *screen_y)
{
    // Perspective projection
    float perspective_z = z + z_position + PERSPECTIVE_DISTANCE;
    if (perspective_z <= 0.1f) perspective_z = 0.1f;  // Prevent division by zero
    
    float scale = PERSPECTIVE_DISTANCE / perspective_z;
    
    *screen_x = CENTER_X + x_offset + (int)(x * BASE_CUBE_SIZE * scale);
    *screen_y = CENTER_Y + (int)(y * BASE_CUBE_SIZE * scale);
}

// Rotate point around Y and X axes
static void rotate_point(float *x, float *y, float *z, float angle_y, float angle_x)
{
    float cos_y = cosf(angle_y);
    float sin_y = sinf(angle_y);
    float cos_x = cosf(angle_x);
    float sin_x = sinf(angle_x);
    
    // Rotate around Y axis
    float temp_x = *x * cos_y - *z * sin_y;
    float temp_z = *x * sin_y + *z * cos_y;
    *x = temp_x;
    *z = temp_z;
    
    // Rotate around X axis
    float temp_y = *y * cos_x - *z * sin_x;
    *z = *y * sin_x + *z * cos_x;
    *y = temp_y;
}

static void update_animation_state(void)
{
    // Update Z position (depth) - oscillating between 0 and max distance
    z_position += z_direction * 3.0f;
    
    // Reverse Z direction when reaching limits
    if (z_position > 80.0f) {
        z_direction = -1.0f;
    } else if (z_position < 0.0f) {
        z_direction = 1.0f;
        z_position = 0.0f;
    }
    
    // Update X offset (left-right movement) - somewhat random
    direction_change_counter++;
    if (direction_change_counter > 8) {  // Change direction randomly every ~8 frames
        if (simple_rand() % 3 == 0) {  // ~33% chance to change direction
            x_direction = -x_direction;
        }
        direction_change_counter = 0;
    }
    
    x_offset += x_direction * 0.8f;
    
    // Keep cube in frame bounds
    if (x_offset > 25.0f) {
        x_offset = 25.0f;
        x_direction = -1.0f;
    } else if (x_offset < -25.0f) {
        x_offset = -25.0f;
        x_direction = 1.0f;
    }
}

static void draw_cube_frame(void)
{
    // Clear canvas (inverted - white background)
    lv_canvas_fill_bg(canvas, lv_color_white(), LV_OPA_COVER);
    
    // Update animation state
    update_animation_state();
    
    // Calculate rotation angles for current frame
    float angle = (float)current_frame * 2.0f * M_PI / FRAME_COUNT;
    float angle_y = angle;
    float angle_x = angle * 0.75f;  // 3/4 perspective
    
    // Transform vertices
    float transformed_vertices[8][3];
    for (int i = 0; i < 8; i++) {
        transformed_vertices[i][0] = cube_vertices[i][0];
        transformed_vertices[i][1] = cube_vertices[i][1];
        transformed_vertices[i][2] = cube_vertices[i][2];
        
        rotate_point(&transformed_vertices[i][0], 
                    &transformed_vertices[i][1], 
                    &transformed_vertices[i][2], 
                    angle_y, angle_x);
    }
    
    // Draw all 12 edges (inverted - black lines on white background)
    lv_draw_line_dsc_t line_dsc;
    lv_draw_line_dsc_init(&line_dsc);
    line_dsc.color = lv_color_black();
    line_dsc.width = 1;
    
    for (int i = 0; i < 12; i++) {
        int v1 = cube_edges[i][0];
        int v2 = cube_edges[i][1];
        
        int x1, y1, x2, y2;
        project_point(transformed_vertices[v1][0], 
                     transformed_vertices[v1][1], 
                     transformed_vertices[v1][2], &x1, &y1);
        project_point(transformed_vertices[v2][0], 
                     transformed_vertices[v2][1], 
                     transformed_vertices[v2][2], &x2, &y2);
        
        // Only draw if points are within reasonable bounds
        if (x1 >= -10 && x1 <= 110 && y1 >= -10 && y1 <= 50 &&
            x2 >= -10 && x2 <= 110 && y2 >= -10 && y2 <= 50) {
            lv_point_t points[2] = {{x1, y1}, {x2, y2}};
            lv_canvas_draw_line(canvas, points, 2, &line_dsc);
        }
    }
}

static void animation_timer_cb(lv_timer_t *timer)
{
    draw_cube_frame();
    current_frame = (current_frame + 1) % FRAME_COUNT;
}

void example_lvgl_demo_ui(lv_disp_t *disp)
{
    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    
    // Create canvas for drawing
    canvas = lv_canvas_create(scr);
    
    // Allocate buffer for canvas
    canvas_buf = lv_mem_alloc(disp->driver->hor_res * disp->driver->ver_res * sizeof(lv_color_t));
    lv_canvas_set_buffer(canvas, canvas_buf, disp->driver->hor_res, disp->driver->ver_res, LV_IMG_CF_TRUE_COLOR);
    
    // Position canvas
    lv_obj_align(canvas, LV_ALIGN_CENTER, 0, 0);
    
    // Start animation timer (32 frames over 2000ms = ~62.5ms per frame)
    animation_timer = lv_timer_create(animation_timer_cb, ANIMATION_DURATION / FRAME_COUNT, NULL);
    
    // Draw initial frame
    draw_cube_frame();
}
