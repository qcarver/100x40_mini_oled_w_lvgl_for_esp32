/*
 * SPDX-FileCopyrightText: 2021-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include "lvgl.h"
#include <math.h>
#include <stdlib.h>
#include <stdbool.h>  // Added for bool type

#define BLOCK_SIZE 6
#define CENTER_X 50
#define CENTER_Y 20
#define ROTATION_FRAMES 64          // Number of rotation frames
#define ROTATION_DURATION 2000      // 2 seconds for full rotation
#define PERSPECTIVE_DISTANCE 300    // Distance for perspective calculation
#define SHAPE_CHANGE_THRESHOLD 20   // Change shape when largest dimension < 20 pixels

// Essential Tetris shapes defined as block coordinates (relative to center)
// I-piece (line)
static const int shape_I[4][2] = {{-1, 0}, {0, 0}, {1, 0}, {2, 0}};

// O-piece (square)
static const int shape_O[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};

// T-piece
static const int shape_T[4][2] = {{-1, 0}, {0, 0}, {1, 0}, {0, 1}};

// L-piece
static const int shape_L[4][2] = {{-1, 0}, {0, 0}, {1, 0}, {1, 1}};

// S-piece (skew)
static const int shape_S[4][2] = {{0, 0}, {1, 0}, {-1, 1}, {0, 1}};

// Array of shape pointers for easy cycling
static const int (*tetris_shapes[5])[2] = {shape_I, shape_O, shape_T, shape_L, shape_S};

static lv_obj_t *canvas;
static lv_color_t *canvas_buf;
static lv_timer_t *animation_timer;
static int current_shape = 0;
static int rotation_frame = 0;

// Animation state variables
static float z_position = 0.0f;
static float x_offset = 0.0f;
static float z_direction = 1.0f;
static float x_direction = 1.0f;
static int direction_change_counter = 0;

// Colors for different shapes
static const lv_color_t shape_colors[5] = {
    LV_COLOR_MAKE(0, 255, 255),    // Cyan for I-piece
    LV_COLOR_MAKE(255, 255, 0),    // Yellow for O-piece  
    LV_COLOR_MAKE(128, 0, 128),    // Purple for T-piece
    LV_COLOR_MAKE(255, 165, 0),    // Orange for L-piece
    LV_COLOR_MAKE(0, 255, 0)       // Green for S-piece
};

// Simple pseudo-random number generator for movement
static int simple_rand(void)
{
    static int seed = 12345;
    seed = (seed * 1103515245 + 12345) & 0x7fffffff;
    return seed;
}

// Rotate a 2D point around origin
static void rotate_point_2d(int *x, int *y, float angle)
{
    float cos_a = cosf(angle);
    float sin_a = sinf(angle);
    
    float new_x = (*x) * cos_a - (*y) * sin_a;  // Added parentheses for clarity
    float new_y = (*x) * sin_a + (*y) * cos_a;
    
    *x = (int)(new_x + 0.5f);  // Round to nearest integer
    *y = (int)(new_y + 0.5f);
}

// Calculate the current scale factor based on perspective
static float calculate_scale_factor(void)
{
    float perspective_z = z_position + PERSPECTIVE_DISTANCE;
    if (perspective_z <= 0.1f) perspective_z = 0.1f;  // Prevent division by zero
    
    return PERSPECTIVE_DISTANCE / perspective_z;
}

// Check if shape should change based on size
static bool should_change_shape(void)
{
    float scale = calculate_scale_factor();
    float scaled_block_size = BLOCK_SIZE * scale;
    
    // For tetris pieces, largest dimension is typically 3-4 blocks
    // I-piece is 4 blocks long, others are typically 3 blocks max
    float largest_dimension = 4.0f * scaled_block_size;
    
    return largest_dimension < SHAPE_CHANGE_THRESHOLD;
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
    
    // Keep shape in frame bounds
    if (x_offset > 25.0f) {
        x_offset = 25.0f;
        x_direction = -1.0f;
    } else if (x_offset < -25.0f) {
        x_offset = -25.0f;
        x_direction = 1.0f;
    }
    
    // Check if we should change shape
    if (should_change_shape()) {
        current_shape = (current_shape + 1) % 5;
        // Reset rotation for smooth transition
        rotation_frame = 0;
    }
}

static void draw_tetris_shape(void)
{
    // Clear canvas
    lv_canvas_fill_bg(canvas, lv_color_black(), LV_OPA_COVER);
    
    // Update animation state
    update_animation_state();
    
    // Calculate rotation angle
    float angle = (float)rotation_frame * 2.0f * M_PI / ROTATION_FRAMES;
    
    // Get current shape and scale
    const int (*current_shape_blocks)[2] = tetris_shapes[current_shape];
    lv_color_t current_color = shape_colors[current_shape];
    float scale = calculate_scale_factor();
    
    // Draw each block of the current shape
    for (int i = 0; i < 4; i++) {
        int block_x = current_shape_blocks[i][0];
        int block_y = current_shape_blocks[i][1];
        
        // Rotate the block position
        rotate_point_2d(&block_x, &block_y, angle);
        
        // Apply perspective scaling and convert to screen coordinates
        int scaled_block_size = (int)(BLOCK_SIZE * scale);
        int screen_x = (int)(CENTER_X + x_offset + block_x * scaled_block_size);
        int screen_y = CENTER_Y + block_y * scaled_block_size;
        
        // Only draw if within canvas bounds and visible size
        if (screen_x + scaled_block_size/2 >= 0 && screen_x - scaled_block_size/2 < 100 && 
            screen_y + scaled_block_size/2 >= 0 && screen_y - scaled_block_size/2 < 40 &&
            scaled_block_size > 0) {
            
            // Draw filled rectangle for the block using correct function signature
            lv_draw_rect_dsc_t rect_dsc;
            lv_draw_rect_dsc_init(&rect_dsc);
            rect_dsc.bg_color = current_color;
            rect_dsc.bg_opa = LV_OPA_COVER;
            rect_dsc.border_color = lv_color_white();
            rect_dsc.border_width = 1;
            rect_dsc.border_opa = LV_OPA_COVER;
            
            // Use the correct function signature: x, y, width, height, dsc
            lv_canvas_draw_rect(canvas, 
                               screen_x - scaled_block_size/2,     // x
                               screen_y - scaled_block_size/2,     // y
                               scaled_block_size,                  // width
                               scaled_block_size,                  // height
                               &rect_dsc);                         // descriptor
        }
    }
}

static void animation_timer_cb(lv_timer_t *timer)
{
    (void)timer;  // Suppress unused parameter warning
    draw_tetris_shape();
    rotation_frame = (rotation_frame + 1) % ROTATION_FRAMES;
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
    
    // Start rotation animation timer (64 frames over 2000ms = ~31.25ms per frame)
    animation_timer = lv_timer_create(animation_timer_cb, ROTATION_DURATION / ROTATION_FRAMES, NULL);
    
    // Draw initial frame
    draw_tetris_shape();
}
