// Places to stand (latitude north +, longitude east +). Anywhere else: type the coordinates in.
#pragma once
struct City { const char *name; float lat, lon; };
static const City CITIES[] = {
    {"Reykjavik", 64.15f, -21.94f}, {"Oslo", 59.91f, 10.75f}, {"Stockholm", 59.33f, 18.07f}, {"Helsinki", 60.17f, 24.94f},
    {"Edinburgh", 55.95f, -3.19f}, {"Dublin", 53.35f, -6.26f}, {"London", 51.51f, -0.13f}, {"Amsterdam", 52.37f, 4.90f},
    {"Brussels", 50.85f, 4.35f}, {"Paris", 48.86f, 2.35f}, {"Berlin", 52.52f, 13.40f}, {"Copenhagen", 55.68f, 12.57f},
    {"Warsaw", 52.23f, 21.01f}, {"Prague", 50.08f, 14.44f}, {"Vienna", 48.21f, 16.37f}, {"Zurich", 47.38f, 8.54f},
    {"Munich", 48.14f, 11.58f}, {"Milan", 45.46f, 9.19f}, {"Rome", 41.90f, 12.50f}, {"Madrid", 40.42f, -3.70f},
    {"Barcelona", 41.39f, 2.17f}, {"Lisbon", 38.72f, -9.14f}, {"Athens", 37.98f, 23.73f}, {"Istanbul", 41.01f, 28.98f},
    {"Kyiv", 50.45f, 30.52f}, {"Moscow", 55.76f, 37.62f}, {"Cairo", 30.04f, 31.24f}, {"Tel Aviv", 32.09f, 34.78f},
    {"Riyadh", 24.71f, 46.68f}, {"Dubai", 25.20f, 55.27f}, {"Tehran", 35.69f, 51.39f}, {"Karachi", 24.86f, 67.01f},
    {"Lahore", 31.55f, 74.34f}, {"Islamabad", 33.68f, 73.05f}, {"Delhi", 28.61f, 77.21f}, {"Mumbai", 19.08f, 72.88f},
    {"Bangalore", 12.97f, 77.59f}, {"Kolkata", 22.57f, 88.36f}, {"Dhaka", 23.81f, 90.41f}, {"Kathmandu", 27.72f, 85.32f},
    {"Colombo", 6.93f, 79.86f}, {"Bangkok", 13.76f, 100.50f}, {"Kuala Lumpur", 3.14f, 101.69f}, {"Singapore", 1.35f, 103.82f},
    {"Jakarta", -6.21f, 106.85f}, {"Manila", 14.60f, 120.98f}, {"Hong Kong", 22.32f, 114.17f}, {"Shanghai", 31.23f, 121.47f},
    {"Beijing", 39.90f, 116.41f}, {"Seoul", 37.57f, 126.98f}, {"Tokyo", 35.68f, 139.69f}, {"Taipei", 25.03f, 121.57f},
    {"Perth", -31.95f, 115.86f}, {"Darwin", -12.46f, 130.84f}, {"Brisbane", -27.47f, 153.03f}, {"Sydney", -33.87f, 151.21f},
    {"Melbourne", -37.81f, 144.96f}, {"Auckland", -36.85f, 174.76f}, {"Honolulu", 21.31f, -157.86f}, {"Anchorage", 61.22f, -149.90f},
    {"Vancouver", 49.28f, -123.12f}, {"Seattle", 47.61f, -122.33f}, {"San Francisco", 37.77f, -122.42f}, {"Los Angeles", 34.05f, -118.24f},
    {"Phoenix", 33.45f, -112.07f}, {"Denver", 39.74f, -104.99f}, {"Dallas", 32.78f, -96.80f}, {"Houston", 29.76f, -95.37f},
    {"Mexico City", 19.43f, -99.13f}, {"Chicago", 41.88f, -87.63f}, {"Toronto", 43.65f, -79.38f}, {"Atlanta", 33.75f, -84.39f},
    {"Miami", 25.76f, -80.19f}, {"Washington", 38.91f, -77.04f}, {"New York", 40.71f, -74.01f}, {"Boston", 42.36f, -71.06f},
    {"Montreal", 45.50f, -73.57f}, {"Havana", 23.11f, -82.37f}, {"Bogota", 4.71f, -74.07f}, {"Lima", -12.05f, -77.04f},
    {"Quito", -0.18f, -78.47f}, {"Santiago", -33.45f, -70.67f}, {"Buenos Aires", -34.60f, -58.38f}, {"Sao Paulo", -23.55f, -46.63f},
    {"Rio de Janeiro", -22.91f, -43.17f}, {"Lagos", 6.52f, 3.38f}, {"Accra", 5.60f, -0.19f}, {"Nairobi", -1.29f, 36.82f},
    {"Addis Ababa", 9.03f, 38.74f}, {"Johannesburg", -26.20f, 28.05f}, {"Cape Town", -33.92f, 18.42f}, {"Casablanca", 33.57f, -7.59f},
    {"Atacama (ALMA)", -23.03f, -67.75f}, {"Mauna Kea", 19.82f, -155.47f}, {"La Palma (ORM)", 28.76f, -17.89f},
};
static const int NCITIES = sizeof(CITIES) / sizeof(CITIES[0]);
