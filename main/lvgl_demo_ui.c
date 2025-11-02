/*
 * SPDX-FileCopyrightText: 2021-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include "lvgl.h"
#include <math.h>
#include <stdlib.h>
#include <stdbool.h>

#define BASE_SIZE 8
#define CENTER_X 50
#define CENTER_Y 20
#define FRAME_COUNT 32
#define ANIMATION_DURATION 2000
#define PERSPECTIVE_DISTANCE 1000  // Increased from 300 for more dramatic depth
#define MAX_EDGES 256  // Maximum edges to track

// Tetris piece types
typedef enum {
    PIECE_I = 0,  // Line: 4 cubes in a row
    PIECE_O = 1,  // Square: 2x2
    PIECE_T = 2,  // T-shape
    PIECE_L = 3,  // L-shape
    PIECE_S = 4   // S-shape
} tetris_piece_t;

// Cube vertex offsets (8 vertices per cube)
static const float cube_vertices[8][3] = {
    {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f},
    {0.5f, 0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f},
    {-0.5f, -0.5f, 0.5f}, {0.5f, -0.5f, 0.5f},
    {0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}
};

// Cube edges (12 edges per cube)
static const int cube_edges[12][2] = {
    {0, 1}, {1, 2}, {2, 3}, {3, 0},  // Front face
    {4, 5}, {5, 6}, {6, 7}, {7, 4},  // Back face
    {0, 4}, {1, 5}, {2, 6}, {3, 7}   // Connecting edges
};

// Define block positions for each Tetris piece (relative positions of cubes)
// I-piece: 4 cubes in a line
static const float blocks_I[4][3] = {
    {-1.5f, 0, 0}, {-0.5f, 0, 0}, {0.5f, 0, 0}, {1.5f, 0, 0}
};

// O-piece: 2x2 square
static const float blocks_O[4][3] = {
    {-0.5f, -0.5f, 0}, {0.5f, -0.5f, 0}, {-0.5f, 0.5f, 0}, {0.5f, 0.5f, 0}
};

// T-piece: T-shape
static const float blocks_T[4][3] = {
    {-1, 0, 0}, {0, 0, 0}, {1, 0, 0}, {0, 1, 0}
};

// L-piece: L-shape
static const float blocks_L[4][3] = {
    {-1, 0, 0}, {0, 0, 0}, {1, 0, 0}, {1, 1, 0}
};

// S-piece: S-shape
static const float blocks_S[4][3] = {
    {-1, 0, 0}, {0, 0, 0}, {0, 1, 0}, {1, 1, 0}
};

// Piece data structure
typedef struct {
    const float (*blocks)[3];
    int block_count;
} tetris_piece_data_t;

static const tetris_piece_data_t piece_data[5] = {
    {blocks_I, 4},
    {blocks_O, 4},
    {blocks_T, 4},
    {blocks_L, 4},
    {blocks_S, 4}
};

// Edge tracking structure
typedef struct {
    int x1, y1, x2, y2;
    bool drawn;
} edge_record_t;

static lv_obj_t *canvas;
static lv_color_t *canvas_buf;
static lv_timer_t *animation_timer;
static int current_frame = 0;

// Animation state
static float z_position = 0.0f;
static float x_offset = 0.0f;
static float z_direction = 1.0f;
static float x_direction = 1.0f;
static int direction_change_counter = 0;

// Rotation axes (0=X, 1=Y, 2=Z)
static int rotation_axes[3] = {1, 0, 0};
static int axis_change_counter = 0;

// Current and next pieces
static tetris_piece_t current_piece = PIECE_I;
static tetris_piece_t next_piece = PIECE_O;
static float morphing_progress = 0.0f;
static bool is_morphing = false;

// Edge tracking
static edge_record_t edges[MAX_EDGES];
static int edge_count = 0;

static int simple_rand(void)
{
    static int seed = 12345;
    seed = (seed * 1103515245 + 12345) & 0x7fffffff;
    return seed;
}

static tetris_piece_t random_piece(void)
{
    return (tetris_piece_t)(simple_rand() % 5);
}

static void project_point(float x, float y, float z, int *screen_x, int *screen_y)
{
    float perspective_z = z + z_position + PERSPECTIVE_DISTANCE;
    if (perspective_z <= 0.1f) perspective_z = 0.1f;
    
    float scale = PERSPECTIVE_DISTANCE / perspective_z;
    
    *screen_x = CENTER_X + (int)(x_offset + x * BASE_SIZE * scale);
    *screen_y = CENTER_Y + (int)(y * BASE_SIZE * scale);
}

static void rotate_point(float *x, float *y, float *z, float angle_x, float angle_y, float angle_z)
{
    float cos_x = cosf(angle_x);
    float sin_x = sinf(angle_x);
    float cos_y = cosf(angle_y);
    float sin_y = sinf(angle_y);
    float cos_z = cosf(angle_z);
    float sin_z = sinf(angle_z);
    
    // Rotate around X
    float temp_y = *y * cos_x - *z * sin_x;
    float temp_z = *y * sin_x + *z * cos_x;
    *y = temp_y;
    *z = temp_z;
    
    // Rotate around Y
    float temp_x = *x * cos_y + *z * sin_y;
    *z = -*x * sin_y + *z * cos_y;
    *x = temp_x;
    
    // Rotate around Z
    temp_x = *x * cos_z - *y * sin_z;
    temp_y = *x * sin_z + *y * cos_z;
    *x = temp_x;
    *y = temp_y;
}

static bool edges_equal(int x1a, int y1a, int x2a, int y2a, int x1b, int y1b, int x2b, int y2b)
{
    // Check if edges are the same (in either direction)
    return (x1a == x1b && y1a == y1b && x2a == x2b && y2a == y2b) ||
           (x1a == x2b && y1a == y2b && x2a == x1b && y2a == y1b);
}

static bool should_skip_edge(int x1, int y1, int x2, int y2)
{
    // Check if this edge has already been recorded
    for (int i = 0; i < edge_count; i++) {
        if (edges_equal(x1, y1, x2, y2, edges[i].x1, edges[i].y1, edges[i].x2, edges[i].y2)) {
            return true;  // Skip this edge - it's a duplicate
        }
    }
    return false;  // Keep this edge
}

static void record_edge(int x1, int y1, int x2, int y2)
{
    if (edge_count < MAX_EDGES) {
        edges[edge_count].x1 = x1;
        edges[edge_count].y1 = y1;
        edges[edge_count].x2 = x2;
        edges[edge_count].y2 = y2;
        edges[edge_count].drawn = false;
        edge_count++;
    }
}

static void update_animation_state(void)
{
    // Update X offset (side-to-side movement)
    direction_change_counter++;
    if (direction_change_counter > 8) {
        if (simple_rand() % 3 == 0) {
            x_direction = -x_direction;
        }
        direction_change_counter = 0;
    }
    
    x_offset += x_direction * 0.8f;
    
    if (x_offset > 25.0f) {
        x_offset = 25.0f;
        x_direction = -1.0f;
    } else if (x_offset < -25.0f) {
        x_offset = -25.0f;
        x_direction = 1.0f;
    }
    
    // Calculate Z position based on distance from center
    // x_offset ranges from -25 to 25, normalize to 0-1
    float norm_x = fabsf(x_offset) / 25.0f;  // 0 at center, 1 at edge
    
    // Distance from center: 0 at center (x_offset=0), 1 at edges (x_offset=±25)
    // We'll use a quadratic to make it more pronounced
    float distance_from_center = norm_x * norm_x;  // Square it for more effect
    
    // Z position: 0 at center (piece is largest), 240 at edges (piece is smallest)
    z_position = distance_from_center * 240.0f;
    
    // Update morphing progress (fade in when piece reaches edge/small)
    if (z_position > 220.0f && !is_morphing) {
        is_morphing = true;
        morphing_progress = 0.0f;
        current_piece = next_piece;
        next_piece = random_piece();
    }
    
    // Update morphing progress (fade in)
    if (is_morphing) {
        morphing_progress += 0.05f;
        if (morphing_progress >= 1.0f) {
            is_morphing = false;
            morphing_progress = 1.0f;
        }
    }
    
    // Randomly change rotation axes
    axis_change_counter++;
    if (axis_change_counter > 16) {
        rotation_axes[0] = simple_rand() % 2;
        rotation_axes[1] = simple_rand() % 2;
        rotation_axes[2] = simple_rand() % 2;
        axis_change_counter = 0;
    }
}

static void draw_piece_frame(void)
{
    // Clear canvas to WHITE
    lv_canvas_fill_bg(canvas, lv_color_white(), LV_OPA_COVER);
    
    update_animation_state();
    
    // Reset edge tracking
    edge_count = 0;
    
    // Calculate rotation angles
    float angle = (float)current_frame * 2.0f * M_PI / FRAME_COUNT;
    float angle_x = angle * rotation_axes[0];
    float angle_y = angle * rotation_axes[1];
    float angle_z = angle * rotation_axes[2];
    
    // Get current piece data
    const tetris_piece_data_t *piece = &piece_data[current_piece];
    
    // Calculate opacity for morphing
    lv_opa_t opacity = (lv_opa_t)(LV_OPA_COVER * morphing_progress);
    
    // First pass: collect all edges
    for (int block = 0; block < piece->block_count; block++) {
        float block_x = piece->blocks[block][0];
        float block_y = piece->blocks[block][1];
        float block_z = piece->blocks[block][2];
        
        // Transform and collect all edges of this cube
        for (int edge = 0; edge < 12; edge++) {
            int v1_idx = cube_edges[edge][0];
            int v2_idx = cube_edges[edge][1];
            
            // Calculate vertices for this cube
            float v1_x = block_x + cube_vertices[v1_idx][0];
            float v1_y = block_y + cube_vertices[v1_idx][1];
            float v1_z = block_z + cube_vertices[v1_idx][2];
            
            float v2_x = block_x + cube_vertices[v2_idx][0];
            float v2_y = block_y + cube_vertices[v2_idx][1];
            float v2_z = block_z + cube_vertices[v2_idx][2];
            
            // Rotate vertices
            rotate_point(&v1_x, &v1_y, &v1_z, angle_x, angle_y, angle_z);
            rotate_point(&v2_x, &v2_y, &v2_z, angle_x, angle_y, angle_z);
            
            // Project to screen
            int x1, y1, x2, y2;
            project_point(v1_x, v1_y, v1_z, &x1, &y1);
            project_point(v2_x, v2_y, v2_z, &x2, &y2);
            
            record_edge(x1, y1, x2, y2);
        }
    }
    
    // Second pass: draw only edges that appear once
    for (int i = 0; i < edge_count; i++) {
        int x1 = edges[i].x1;
        int y1 = edges[i].y1;
        int x2 = edges[i].x2;
        int y2 = edges[i].y2;
        
        // Check if this edge appears elsewhere in the list
        int appearance_count = 0;
        for (int j = 0; j < edge_count; j++) {
            if (edges_equal(x1, y1, x2, y2, edges[j].x1, edges[j].y1, edges[j].x2, edges[j].y2)) {
                appearance_count++;
            }
        }
        
        // Only draw if this edge appears exactly once
        if (appearance_count == 1) {
            lv_draw_line_dsc_t line_dsc;
            lv_draw_line_dsc_init(&line_dsc);
            line_dsc.color = lv_color_black();
            line_dsc.width = 1;
            line_dsc.opa = opacity;
            
            lv_point_t points[2] = {{x1, y1}, {x2, y2}};
            lv_canvas_draw_line(canvas, points, 2, &line_dsc);
        }
    }
}

static void animation_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    draw_piece_frame();
    current_frame = (current_frame + 1) % FRAME_COUNT;
}

// Calculate center of mass for each piece
static float get_piece_center_x(tetris_piece_t piece)
{
    const tetris_piece_data_t *p = &piece_data[piece];
    float sum_x = 0.0f;
    
    for (int i = 0; i < p->block_count; i++) {
        sum_x += p->blocks[i][0];
    }
    
    return sum_x / p->block_count;
}

void example_lvgl_demo_ui(lv_disp_t *disp)
{
    lv_obj_t *scr = lv_disp_get_scr_act(disp);
    
    canvas = lv_canvas_create(scr);
    
    canvas_buf = lv_mem_alloc(disp->driver->hor_res * disp->driver->ver_res * sizeof(lv_color_t));
    lv_canvas_set_buffer(canvas, canvas_buf, disp->driver->hor_res, disp->driver->ver_res, LV_IMG_CF_TRUE_COLOR);
    
    lv_obj_align(canvas, LV_ALIGN_CENTER, 0, 0);
    
    animation_timer = lv_timer_create(animation_timer_cb, ANIMATION_DURATION / FRAME_COUNT, NULL);
    
    // Randomize initial piece
    current_piece = random_piece();
    next_piece = random_piece();
    
    // Center the initial piece
    x_offset = -get_piece_center_x(current_piece) * BASE_SIZE;
    
    draw_piece_frame();
}
