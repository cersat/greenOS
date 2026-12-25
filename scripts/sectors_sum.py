SECTOR_SIZE = 512
START_SECTOR = 1
END_SECTOR = 199  # inclusive

num_sectors = END_SECTOR - START_SECTOR  # 199 sectors

with open("disk.img", "rb") as f:
    f.seek(START_SECTOR * SECTOR_SIZE)
    data = f.read(num_sectors * SECTOR_SIZE)

total_sum = sum(data)
result_int = total_sum % 512 

print(result_int)
